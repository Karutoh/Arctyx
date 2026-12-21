#pragma once

#if defined(_MSC_VER)
#pragma warning(disable: 4190)
#endif

#if defined(_WIN32)
#define ARCTYX_PLUGIN_API extern "C" __declspec(dllexport)
#else
#define ARCTYX_PLUGIN_API extern "C"
#endif
