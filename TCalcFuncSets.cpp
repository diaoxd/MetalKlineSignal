#include "stdafx.h"
#include "TCalcFuncSets.h"
#include <string.h>

#define LOOKBACK 5

// 静态缓存：INIT计算后缓存结果，后续调用直接读取
static float* g_baseKline = NULL;
static float* g_direction = NULL;
static int    g_dataLen = 0;
static int    g_needRecalc = 1;

// 找第一个转折点：最早局部最低点 + 往后第一根收涨K线
// TDX数据约定：index 0 = 最新K线，index越大 = 越早
// "前一日" = index + 1，所以 C[i] >= C[i+1] 表示收涨
static int _find_first_turn(int n, float* H, float* L, float* C)
{
	int i = 0, j = 0, k = 0;
	float curLow = 0.0f;
	int isSwingLow = 0;

	if (n < LOOKBACK * 2 + 1) return -1;

	// 从旧到新遍历，找最早局部最低点（前后各LOOKBACK根K线中最低）
	for (i = n - 1 - LOOKBACK; i >= LOOKBACK; i--) {
		curLow = L[i];
		isSwingLow = 1;
		for (j = i + LOOKBACK; j >= i - LOOKBACK; j--) {
			if (j == i || j < 0 || j >= n) continue;
			if (L[j] <= curLow) {
				isSwingLow = 0;
				break;
			}
		}

		if (isSwingLow) {
			// 从该低点往新方向找第一根收涨K线（C >= 前日C）
			for (k = i; k >= 0; k--) {
				if (k + 1 < n && C[k] >= C[k + 1]) {
					return k;
				}
			}
			return i;
		}
	}

	// 没找到局部最低点 → 用全局最低点兜底
	{
		int lowestIdx = n - 1;
		float lowestVal = L[n - 1];
		for (i = n - 2; i >= 0; i--) {
			if (L[i] < lowestVal) {
				lowestVal = L[i];
				lowestIdx = i;
			}
		}
		for (k = lowestIdx; k >= 0; k--) {
			if (k + 1 < n && C[k] >= C[k + 1]) {
				return k;
			}
		}
		return lowestIdx;
	}
}

static void _free_cache(void)
{
	if (g_baseKline) { delete[] g_baseKline; g_baseKline = NULL; }
	if (g_direction) { delete[] g_direction; g_direction = NULL; }
	g_dataLen = 0;
	g_needRecalc = 1;
}

// 核心计算：确保缓存已算好，DataLen变化时自动重算
static void _ensure_cache(int n, float* H, float* L, float* C)
{
	int turnIdx = -1, i = 0;
	float current_long = 0.0f;
	float current_short = 0.0f;
	int current_dir = 0;

	if (!g_needRecalc && g_dataLen == n && g_baseKline && g_direction)
		return;

	_free_cache();
	g_baseKline = new float[n];
	g_direction = new float[n];
	if (!g_baseKline || !g_direction) return;
	memset(g_baseKline, 0, n * sizeof(float));
	memset(g_direction, 0, n * sizeof(float));

	turnIdx = _find_first_turn(n, H, L, C);
	if (turnIdx < 0) {
		g_dataLen = n;
		g_needRecalc = 0;
		return;
	}

	// 转折K线 = 第一个基准K线，初始方向做多(1)
	g_baseKline[turnIdx] = 1.0f;
	g_direction[turnIdx] = 1.0f;

	// 通道上下轨初始值 = 转折K线的最高/最低价
	current_long = H[turnIdx];
	current_short = L[turnIdx];
	current_dir = 1;

	// 从转折点往新方向逐根判断
	// C > 上轨 → 做多基准K线，重置通道
	// C < 下轨 → 做空基准K线，重置通道
	for (i = turnIdx - 1; i >= 0; i--) {
		g_direction[i] = (float)current_dir;

		if (C[i] > current_long) {
			g_baseKline[i] = 1.0f;
			current_long = H[i];
			current_short = L[i];
			current_dir = 1;
		}
		else if (C[i] < current_short) {
			g_baseKline[i] = 1.0f;
			current_long = H[i];
			current_short = L[i];
			current_dir = -1;
		}
		else if (C[i] == H[i] && H[i] > current_long) {
			g_baseKline[i] = 1.0f;
			current_long = H[i];
			current_short = L[i];
			current_dir = 1;
		}
		else if (C[i] == L[i] && L[i] < current_short) {
			g_baseKline[i] = 1.0f;
			current_long = H[i];
			current_short = L[i];
			current_dir = -1;
		}

		g_direction[i] = (float)current_dir;
	}

	g_dataLen = n;
	g_needRecalc = 0;
}

// === 通达信对外函数 ===

// TDXDLL1(H, L, C) — 初始化，计算全部K线数据并缓存
void MetalInit(int DataLen, float* pOut, float* pHigh, float* pLow, float* pClose)
{
	_ensure_cache(DataLen, pHigh, pLow, pClose);
}

// TDXDLL2(H, L, C) — 获取基准K线：1=基准K线，0=非基准
void MetalBaseKline(int DataLen, float* pOut, float* pHigh, float* pLow, float* pClose)
{
	_ensure_cache(DataLen, pHigh, pLow, pClose);
	if (g_baseKline) {
		memcpy(pOut, g_baseKline, DataLen * sizeof(float));
	}
}

// TDXDLL5(H, L, C) — 获取方向：1=做多，0=盘整，-1=做空
void MetalDirection(int DataLen, float* pOut, float* pHigh, float* pLow, float* pClose)
{
	_ensure_cache(DataLen, pHigh, pLow, pClose);
	if (g_direction) {
		memcpy(pOut, g_direction, DataLen * sizeof(float));
	}
}

// TDXDLL6(H, L, C) — 获取最近基准K线位置：对应位置=1，其他=0
void MetalLastBaseKline(int DataLen, float* pOut, float* pHigh, float* pLow, float* pClose)
{
	int i = 0, lastIdx = -1;

	_ensure_cache(DataLen, pHigh, pLow, pClose);
	if (!g_baseKline) return;

	// 找最新的基准K线（index最小 = 时间最新）
	for (i = 0; i < DataLen; i++) {
		if (g_baseKline[i] > 0.5f) {
			lastIdx = i;
			break;
		}
	}

	memset(pOut, 0, DataLen * sizeof(float));
	if (lastIdx >= 0) {
		pOut[lastIdx] = 1.0f;
	}
}

// === 注册函数表 ===

PluginTCalcFuncInfo g_CalcFuncSets[] =
{
	{1, (pPluginFUNC)&MetalInit},
	{2, (pPluginFUNC)&MetalBaseKline},
	{5, (pPluginFUNC)&MetalDirection},
	{6, (pPluginFUNC)&MetalLastBaseKline},
	{0, NULL},
};

BOOL RegisterTdxFunc(PluginTCalcFuncInfo** pFun)
{
	if (*pFun == NULL)
	{
		(*pFun) = g_CalcFuncSets;
		return TRUE;
	}
	return FALSE;
}
