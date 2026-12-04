/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — version identity.
 */
#ifndef XENON_VERSION_H
#define XENON_VERSION_H

#define XENON_NAME          "XENON OS"
#define XENON_TAGLINE       "Engineered for Speed."
#define XENON_VERSION_MAJOR 0
#define XENON_VERSION_MINOR 2
#define XENON_VERSION_PATCH 0
#define XENON_VERSION       "0.3.0"
#define XENON_MILESTONE     "V0.3 Memory Management"
#define XENON_ARCH          "x86_64"

#if defined(XENON_DEBUG) && XENON_DEBUG
#  define XENON_BUILD_TYPE  "debug"
#else
#  define XENON_BUILD_TYPE  "release"
#endif

#endif /* XENON_VERSION_H */
