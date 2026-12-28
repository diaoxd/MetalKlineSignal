#include "stdafx.h"
#include "TCalcFuncSets.h"
#include <string.h>
#include <stdio.h>
#include <time.h>

#define LOOKBACK 5
#define LOGFILE "c:\\tool\\stock\\metal_signal_log.txt"
#define EPS 0.0001f

// === 通达信内存偏移（已知结构，版本变动需更新）===
// 基址 = GetModuleHandle(NULL)，即 tdxw.exe 加载基址
#define OFF_LAST_PRICE   0x971B48  // 最新成交价 Float
#define OFF_BUY1_P       0x971B78  // 买一价 Float
#define OFF_BUY2_P       0x971B7C  // 买二价 Float
#define OFF_BUY3_P       0x971B80  // 买三价 Float
// 卖盘价区：971B64~971B74 附近（待验证）
#define OFF_BUY1_V       0x971B8C  // 买一股数 Int32（手）
#define OFF_BUY2_V       0x971B90  // 买二股数 Int32（手）
#define OFF_BUY3_V       0x971B94  // 买三股数 Int32（手）
// 卖盘股数区：971BA0 附近（待验证）

#define TICKFILE "c:\\tool\\stock\\tick_signal.txt"

// 静态缓存：INIT计算后缓存结果，后续调用直接读取
static float* g_baseKline = NULL;
static float* g_direction = NULL;
static int    g_dataLen = 0;
static int    g_needRecalc = 1;

static void _log(const char* msg)
{
	FILE* fp = fopen(LOGFILE, "a+");
	if (fp) {
		fwrite(msg, strlen(msg), 1, fp);
		fclose(fp);
	}
}

// === 诊断用：打印全量收盘价+下标 ===
static void _dump_array_direction(int n, float* H, float* L, float* C)
{
	char buf[128];
	FILE* fp = NULL;
	int i = 0;

	fp = fopen("c:\\tool\\stock\\close_dump.txt", "w");
	if (!fp) return;

	fprintf(fp, "DataLen=%d\n", n);
	fprintf(fp, "index,Close\n");
	for (i = 0; i < n; i++) {
		fprintf(fp, "%d,%.2f\n", i, C[i]);
	}
	fclose(fp);
}

// TDX数据约定：index 0 = 最旧，index 越大 = 越新（越靠近当前）
// "前一日" = index - 1（更小的index = 更旧的一天）
// "C >= 前日C" = C[i] >= C[i-1]

// 找第一个转折点：最早局部最低点 + 往后第一根收涨K线
static int _find_first_turn(int n, float* H, float* L, float* C)
{
	int i = 0, j = 0, k = 0;
	float curLow = 0.0f;
	int isSwingLow = 0;

	if (n < LOOKBACK * 2 + 1) return -1;

	// 从旧到新遍历，找最早局部最低点（前后各LOOKBACK根K线中最低）
	for (i = LOOKBACK; i < n - LOOKBACK; i++) {
		curLow = L[i];
		isSwingLow = 1;
		for (j = i - LOOKBACK; j <= i + LOOKBACK; j++) {
			if (j == i || j < 0 || j >= n) continue;
			if (L[j] <= curLow + EPS) {
				isSwingLow = 0;
				break;
			}
		}

		if (isSwingLow) {
			{
				char buf[256];
				//sprintf_s(buf, sizeof(buf), "[find_turn] swing_low at idx=%d L=%.2f\n", i, curLow);
				//_log(buf);
			}
			// 从该低点往新方向找第一根收涨K线（C >= 前日C）
			for (k = i; k < n; k++) {
				if (k > 0 && C[k] >= C[k - 1]) {
					/*{
						char buf[256];
						sprintf_s(buf, sizeof(buf), "[find_turn] turn_idx=%d C=%.2f >= prevC=%.2f\n", k, C[k], C[k-1]);
						_log(buf);
					}*/
					return k;
				}
			}
			/*{
				char buf[256];
				sprintf_s(buf, sizeof(buf), "[find_turn] no rise after swing, return swing idx=%d\n", i);
				_log(buf);
			}*/
			return i;
		}
	}

	// 没找到局部最低点 → 用全局最低点兜底
	{
		int lowestIdx = 0;
		float lowestVal = L[0];
		for (i = 1; i < n; i++) {
			if (L[i] < lowestVal) {
				lowestVal = L[i];
				lowestIdx = i;
			}
		}
		/*{
			char buf[256];
			sprintf_s(buf, sizeof(buf), "[find_turn] fallback global_low idx=%d L=%.2f\n", lowestIdx, lowestVal);
			_log(buf);
		}*/
		for (k = lowestIdx; k < n; k++) {
			if (k > 0 && C[k] >= C[k - 1]) {
				/*{
					char buf[256];
					sprintf_s(buf, sizeof(buf), "[find_turn] fallback turn_idx=%d C=%.2f\n", k, C[k]);
					_log(buf);
				}*/
				return k;
			}
		}
		/*{
			char buf[256];
			sprintf_s(buf, sizeof(buf), "[find_turn] fallback no rise, return lowest idx=%d\n", lowestIdx);
			_log(buf);
		}*/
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

	{
		char buf[256];
		sprintf_s(buf, sizeof(buf), "[ensure_cache] DataLen=%d turnIdx=%d H=%.2f L=%.2f C=%.2f\n",
			n, turnIdx, H[turnIdx], L[turnIdx], C[turnIdx]);
		_log(buf);
	}

	// 从转折点往新方向（index增大）逐根判断
	// Long:  C >= 最近基准K线最高价 → 做多基准K线，上下轨重置为该K线H/L
	// Short: C <= 最近基准K线最低价 → 做空基准K线，上下轨重置为该K线H/L
	for (i = turnIdx + 1; i < n; i++) {
		g_direction[i] = (float)current_dir;

		if (C[i] + EPS >= current_long) {
			g_baseKline[i] = 1.0f;
			/*{
				char buf[256];
				sprintf_s(buf, sizeof(buf), "[base] idx=%d LONG  C=%.2f >= long=%.2f  newH=%.2f newL=%.2f\n",
					i, C[i], current_long, H[i], L[i]);
				_log(buf);
			}*/
			current_long = H[i];
			current_short = L[i];
			current_dir = 1;
		}
		else if (C[i] <= current_short + EPS) {
			g_baseKline[i] = 1.0f;
			/*{
				char buf[256];
				sprintf_s(buf, sizeof(buf), "[base] idx=%d SHORT C=%.2f <= short=%.2f  newH=%.2f newL=%.2f\n",
					i, C[i], current_short, H[i], L[i]);
				_log(buf);
			}*/
			current_long = H[i];
			current_short = L[i];
			current_dir = -1;
		}

		g_direction[i] = (float)current_dir;
	}

	g_dataLen = n;
	g_needRecalc = 0;

	// 输出最近的基准K线和方向摘要（index大 = 靠近当前）
	{
		int cnt = 0;
		char buf[512];
		int start = 0;
		//_log("[dump] baseKline/direction (index越大越新, 最后20条):\n");
		start = n - 20;
		if (start < 0) start = 0;
		for (i = start; i < n; i++) {
			if (g_baseKline[i] > 0.5f || g_direction[i] != 0.0f) {
			/*	sprintf_s(buf, sizeof(buf), "  idx=%d  base=%.0f  dir=%.0f  C=%.2f H=%.2f L=%.2f\n",
					i, g_baseKline[i], g_direction[i], C[i], H[i], L[i]);
				_log(buf);*/
				cnt++;
			}
		}
		if (cnt == 0) {
			_log("[dump] (no base klines found)\n");
		}
		/*sprintf_s(buf, sizeof(buf), "[dump] total base klines = ");
		_log(buf);*/
		cnt = 0;
		for (i = 0; i < n; i++) {
			if (g_baseKline[i] > 0.5f) cnt++;
		}
		/*sprintf_s(buf, sizeof(buf), "%d / %d\n", cnt, n);
		_log(buf);*/
	}
}

// === 通达信对外函数 ===

// TDXDLL1(H, L, C) — 初始化，计算全部K线数据并缓存
void MetalInit(int DataLen, float* pOut, float* pHigh, float* pLow, float* pClose)
{
	// 强制重算：DataLen不变但数组内容可能已更新（窗口平移），
	// 避免 close_dump.txt 和 metal_signal_log.txt 数据不一致
	g_needRecalc = 1;
	//_dump_array_direction(DataLen, pHigh, pLow, pClose);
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

	// 找最新的基准K线（index最大 = 时间最新）
	for (i = DataLen - 1; i >= 0; i--) {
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

// === 实时Tick数据写出（分笔周期用）===
// 从内存直接读取盘口价格/股数，写到文件供QMT读取
void MetalTick(int DataLen, float* pOut, float* pHigh, float* pLow, float* pClose)
{
	HMODULE hExe = GetModuleHandle(NULL);
	BYTE* pBase = (BYTE*)hExe;
	FILE* fp = NULL;
	static float s_lastPrice = 0.0f;

	if (!pBase) return;

	// 读内存：盘口数据
	float lastPrice = *(float*)(pBase + OFF_LAST_PRICE);
	float buy1P = *(float*)(pBase + OFF_BUY1_P);
	float buy2P = *(float*)(pBase + OFF_BUY2_P);
	float buy3P = *(float*)(pBase + OFF_BUY3_P);
	int   buy1V = *(int*)(pBase + OFF_BUY1_V);
	int   buy2V = *(int*)(pBase + OFF_BUY2_V);
	int   buy3V = *(int*)(pBase + OFF_BUY3_V);

	// 当前算法方向（最后一根K线的方向）
	float curDir = 0.0f;
	if (g_direction && g_dataLen > 0)
		curDir = g_direction[g_dataLen - 1];

	// 价格没变则跳过（减少磁盘IO）
	if (lastPrice == s_lastPrice)
		return;
	s_lastPrice = lastPrice;

	fp = fopen(TICKFILE, "w");
	if (fp) {
		fprintf(fp, "%.2f,%.2f,%.2f,%.2f,%d,%d,%d,%.0f\n",
			lastPrice,
			buy1P, buy2P, buy3P,
			buy1V, buy2V, buy3V,
			curDir);
		fclose(fp);
	}
}

// === 注册函数表 ===

PluginTCalcFuncInfo g_CalcFuncSets[] =
{
	{1, (pPluginFUNC)&MetalInit},
	{2, (pPluginFUNC)&MetalBaseKline},
	{5, (pPluginFUNC)&MetalDirection},
	{6, (pPluginFUNC)&MetalLastBaseKline},
	{7, (pPluginFUNC)&MetalTick},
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
