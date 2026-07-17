#include "version.h"

/* Ensure the CURRENT_VERSION string is present in the final binary so
   post-build verification and `esptool image_info` can detect it. */
__attribute__((used, retain))
const char app_version[] = CURRENT_VERSION;
