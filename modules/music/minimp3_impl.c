#include "zcsr/platform_predicates.h"
/* minimp3 implementation translation unit. */
#if ZCSR_COMPILER_IS_MSVC
#pragma warning(push)
#pragma warning(disable: 4244 4245 4456 4457 4701)
#endif
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_FLOAT_OUTPUT
#include "../../third_party/minimp3.h"
#if ZCSR_COMPILER_IS_MSVC
#pragma warning(pop)
#endif
