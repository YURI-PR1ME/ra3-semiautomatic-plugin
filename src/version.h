#pragma once

// User-visible release version. The launcher title, game panel and DLL log
// all use these values, so one edit keeps the single-file release in sync.
// RA3_LINK_PROBE builds only the observation launcher used by linking_test.
#if defined(RA3_LINK_PING)
#define ADJUTANT_VERSION "2.7.1-linkprobe5"
#define ADJUTANT_VERSION_WIDE L"2.7.1-linkprobe5"
#elif defined(RA3_LINK_CLASSIC)
#define ADJUTANT_VERSION "2.7.1-linkprobe4"
#define ADJUTANT_VERSION_WIDE L"2.7.1-linkprobe4"
#elif defined(RA3_LINK_TIMING)
#define ADJUTANT_VERSION "2.7.1-linkprobe3"
#define ADJUTANT_VERSION_WIDE L"2.7.1-linkprobe3"
#elif defined(RA3_LINK_PROBE)
#define ADJUTANT_VERSION "2.7.1-linkprobe2"
#define ADJUTANT_VERSION_WIDE L"2.7.1-linkprobe2"
#else
#define ADJUTANT_VERSION "2.7.1"
#define ADJUTANT_VERSION_WIDE L"2.7.1"
#endif
