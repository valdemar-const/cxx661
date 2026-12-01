// Export macros of the arinc661-rpc library.
#pragma once

#if defined(ARINC661_STATIC)
#define ARINC661_RPC_API
#elif defined(_WIN32)
#if defined(ARINC661_RPC_EXPORTS)
#define ARINC661_RPC_API __declspec(dllexport)
#else
#define ARINC661_RPC_API __declspec(dllimport)
#endif
#else
#define ARINC661_RPC_API __attribute__((visibility("default")))
#endif
