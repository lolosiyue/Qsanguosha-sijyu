#ifndef QSAN_WEB_HOST_FEATURE_H
#define QSAN_WEB_HOST_FEATURE_H

// Only qsanguosha_server compiles and links the static web host. The XP and Excel
// servers share its entry sources, so every use there is gated on this macro.
#ifndef QSAN_ENABLE_WEBHOST
#define QSAN_ENABLE_WEBHOST 0
#endif

#endif
