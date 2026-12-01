// Export macros of the arinc661-script library.
#pragma once

#if defined(ARINC661_STATIC)
#define ARINC661_SCRIPT_API
#elif defined(_WIN32)
#if defined(ARINC661_SCRIPT_EXPORTS)
#define ARINC661_SCRIPT_API __declspec(dllexport)
#else
#define ARINC661_SCRIPT_API __declspec(dllimport)
#endif
#else
#define ARINC661_SCRIPT_API __attribute__((visibility("default")))
#endif
