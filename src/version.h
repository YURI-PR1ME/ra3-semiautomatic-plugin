#pragma once

// The unified launcher identifies the package. Embedded modules keep their
// original panel and log versions for compatibility with the two report tools.
#if defined(RA3_UNIFIED_LAUNCHER)
#define ADJUTANT_VERSION "2.9.1"
#define ADJUTANT_VERSION_WIDE L"2.9.1"
#elif defined(RA3_ONLINE_MERGE)
#define ADJUTANT_VERSION "2.9.0-online-merge2"
#define ADJUTANT_VERSION_WIDE L"2.9.0-online-merge2"
#elif defined(RA3_ONLINE_TIMING)
#define ADJUTANT_VERSION "2.9.0-ai-timing-0.1"
#define ADJUTANT_VERSION_WIDE L"2.9.0-ai-timing-0.1"
#elif defined(RA3_ONLINE_RECEIVER)
#define ADJUTANT_VERSION "2.9.0-online-receiver-0.1"
#define ADJUTANT_VERSION_WIDE L"2.9.0-online-receiver-0.1"
#elif defined(RA3_ONLINE_PRESET)
#define ADJUTANT_VERSION "2.8.0-online-beta3-preset"
#define ADJUTANT_VERSION_WIDE L"2.8.0-online-beta3-preset"
#elif defined(RA3_ONLINE_BETA)
#define ADJUTANT_VERSION "2.8.0-online-beta2"
#define ADJUTANT_VERSION_WIDE L"2.8.0-online-beta2"
#elif defined(RA3_ONLINE_ALPHA)
#define ADJUTANT_VERSION "2.8.0-online-alpha1b"
#define ADJUTANT_VERSION_WIDE L"2.8.0-online-alpha1b"
#else
#define ADJUTANT_VERSION "2.7.1"
#define ADJUTANT_VERSION_WIDE L"2.7.1"
#endif
