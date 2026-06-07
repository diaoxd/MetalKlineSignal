#ifndef __PLUGIN_TCALC_FUNC
#define __PLUGIN_TCALC_FUNC

#ifndef BOOL
#ifdef _WIN32
#include <windows.h>
#else
typedef int BOOL;
#define TRUE 1
#define FALSE 0
#endif
#endif

#pragma pack(push,1)

typedef void(*pPluginFUNC)(int, float*, float*, float*, float*);

typedef struct tagPluginTCalcFuncInfo
{
	unsigned short      nFuncMark;
	pPluginFUNC         pCallFunc;
}PluginTCalcFuncInfo;

typedef BOOL(*pRegisterPluginFUNC)(PluginTCalcFuncInfo**);

#pragma pack(pop)
#endif
