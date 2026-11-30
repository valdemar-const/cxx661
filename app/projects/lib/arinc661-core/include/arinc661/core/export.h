// Export macros of the arinc661-core library.
#pragma once

#if defined(ARINC661_STATIC)
#define ARINC661_CORE_API
#elif defined(_WIN32)
#if defined(ARINC661_CORE_EXPORTS)
#define ARINC661_CORE_API __declspec(dllexport)
#else
#define ARINC661_CORE_API __declspec(dllimport)
#endif
#else
#define ARINC661_CORE_API __attribute__((visibility("default")))
#endif
