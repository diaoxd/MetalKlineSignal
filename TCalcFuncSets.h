#ifndef __TCALC_FUNC_SETS
#define __TCALC_FUNC_SETS
#include "PluginTCalcFunc.h"

#ifdef __cplusplus
extern "C"
{
#endif
	__declspec(dllexport) BOOL RegisterTdxFunc(PluginTCalcFuncInfo** pFun);
#ifdef __cplusplus
}
#endif

// 子功能函数: (DataLen, pOut, pHigh, pLow, pClose)
void MetalInit(int DataLen, float* pOut, float* pHigh, float* pLow, float* pClose);
void MetalBaseKline(int DataLen, float* pOut, float* pHigh, float* pLow, float* pClose);
void MetalDirection(int DataLen, float* pOut, float* pHigh, float* pLow, float* pClose);
void MetalLastBaseKline(int DataLen, float* pOut, float* pHigh, float* pLow, float* pClose);
// TDXDLL7(H,L,C) — 实时tick数据写出（分笔周期用）
// 注：此函数仅做内存盘口读写，无需STKLABEL/STKNAME参数
void MetalTick(int DataLen, float* pOut, float* pHigh, float* pLow, float* pClose);

#endif
