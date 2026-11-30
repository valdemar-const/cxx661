// Export macros of the arinc661-ui-wx library.
#pragma once

#if defined(ARINC661_STATIC)
#define ARINC661_UI_WX_API
#elif defined(_WIN32)
#if defined(ARINC661_UI_WX_EXPORTS)
#define ARINC661_UI_WX_API __declspec(dllexport)
#else
#define ARINC661_UI_WX_API __declspec(dllimport)
#endif
#else
#define ARINC661_UI_WX_API __attribute__((visibility("default")))
#endif
