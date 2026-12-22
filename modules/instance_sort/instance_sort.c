/* Module registration TU for the instance_sort pipeline stage (adjudication 7 / 裁决 7).
 *
 * The stage itself is header-inline (include/zcsr/instance_sort.h) so any
 * renderer TU can compile it without a separate static-lib link edge. This
 * translation unit exists so modules/instance_sort is a registered module
 * under the zero-coupling build rule; it keeps no external symbol.
 */

#include "zcsr/instance_sort.h"
#include "zcsr/platform_predicates.h"

#if ZCSR_COMPILER_IS_GNU_STYLE
static const char zcsr_instance_sort_module_marker[] __attribute__((unused)) = "instance_sort";
#else
static const char zcsr_instance_sort_module_marker[] = "instance_sort";
#endif
