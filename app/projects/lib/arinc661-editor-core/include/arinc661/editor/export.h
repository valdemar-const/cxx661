// Export macros of the arinc661-editor-core library.
#pragma once

#if defined(ARINC661_STATIC)
#define ARINC661_EDITOR_API
#elif defined(_WIN32)
#if defined(ARINC661_EDITOR_EXPORTS)
#define ARINC661_EDITOR_API __declspec(dllexport)
#else
#define ARINC661_EDITOR_API __declspec(dllimport)
#endif
#else
#define ARINC661_EDITOR_API __attribute__((visibility("default")))
#endif
