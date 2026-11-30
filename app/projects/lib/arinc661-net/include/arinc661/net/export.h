// Export macros of the arinc661-net library.
#pragma once

#if defined(ARINC661_STATIC)
#define ARINC661_NET_API
#elif defined(_WIN32)
#if defined(ARINC661_NET_EXPORTS)
#define ARINC661_NET_API __declspec(dllexport)
#else
#define ARINC661_NET_API __declspec(dllimport)
#endif
#else
#define ARINC661_NET_API __attribute__((visibility("default")))
#endif
