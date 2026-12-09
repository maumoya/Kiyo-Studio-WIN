/* Kiyo Studio for Windows: the one place version numbers live. The .rc files (Explorer > Properties > Details,
   Task Manager) and the code (kiyo-studio --version, kiyoctl --version) both read this file, so they cannot drift.
   CI checks each built exe's version resource against what the exe itself prints. Bump the numbers and the
   matching string together; tools/check-version.ps1 fails CI if they differ. */
#ifndef KIYO_VERSION_H
#define KIYO_VERSION_H

/* Kiyo Studio (the window app); also the product version of every file in the bundle. */
#define STUDIO_VER_MAJOR 0
#define STUDIO_VER_MINOR 6
#define STUDIO_VER_PATCH 3
#define STUDIO_VER_STR "0.6.3"

/* kiyoctl (the command line tool) has its own version line. */
#define KIYOCTL_VER_MAJOR 0
#define KIYOCTL_VER_MINOR 6
#define KIYOCTL_VER_PATCH 0
#define KIYOCTL_VER_STR "0.6.0"

#endif
