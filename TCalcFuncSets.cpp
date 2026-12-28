#include "stdafx.h"
#include "TCalcFuncSets.h"
#include <string.h>
#include <stdio.h>
#include <time.h>

#define LOGFILE "c:\\tool\\stock\\metal_signal_log.txt"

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
static int    g_cacheCapacity = 0;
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

// TDX数据约定：index 0 = 最旧，index越大 = 越新。
// 第0根K线建立初始上下边界，后续K线按收盘价突破边界逐根推进。
static void _ensure_cache(int n, float* H, float* L, float* C)
{
	int i = 0;
	float current_long = 0.0f;
	float current_short = 0.0f;
	int current_dir = 0;

	if (n <= 0 || !H || !L || !C)
		return;

	if (!g_needRecalc && g_dataLen == n && g_baseKline && g_direction)
		return;

	if (!g_baseKline || !g_direction || g_cacheCapacity < n) {
		if (g_baseKline) { delete[] g_baseKline; g_baseKline = NULL; }
		if (g_direction) { delete[] g_direction; g_direction = NULL; }

		g_baseKline = new float[n];
		g_direction = new float[n];
		g_cacheCapacity = n;
	}

	if (!g_baseKline || !g_direction) return;
	memset(g_baseKline, 0, n * sizeof(float));
	memset(g_direction, 0, n * sizeof(float));

	// 第0根K线只建立初始边界，方向为0。
	// 方向将在后续收盘价突破该K线的最高价或最低价时确定。
	g_baseKline[0] = 1.0f;
	g_direction[0] = 0.0f;
	current_long = H[0];
	current_short = L[0];

	{
		char buf[256];
		sprintf_s(buf, sizeof(buf), "[ensure_cache] DataLen=%d initialIdx=0 H=%.2f L=%.2f C=%.2f\n",
			n, H[0], L[0], C[0]);
		_log(buf);
	}

	// 从旧到新逐根判断。
	// 收盘价低于当前基准K线最低价，建立新的做空基准K线。
	// 收盘价高于当前基准K线最高价，建立新的做多基准K线。
	for (i = 1; i < n; i++) {
		if (C[i] < current_short) {
			g_baseKline[i] = 1.0f;
			current_dir = -1;
			current_long = H[i];
			current_short = L[i];
		}
		else if (C[i] > current_long) {
			g_baseKline[i] = 1.0f;
			current_dir = 1;
			current_long = H[i];
			current_short = L[i];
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
