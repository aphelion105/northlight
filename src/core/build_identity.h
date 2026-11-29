#pragma once

#ifdef NORTHLIGHT_BUILD_INFO_EXTERN
extern const char northlight_source_id[];
extern const char northlight_build_utc[];
#define NORTHLIGHT_SOURCE_ID northlight_source_id
#define NORTHLIGHT_BUILD_UTC northlight_build_utc
#endif

#ifndef NORTHLIGHT_SOURCE_ID
#define NORTHLIGHT_SOURCE_ID "unrecorded"
#endif
#ifndef NORTHLIGHT_BUILD_UTC
#define NORTHLIGHT_BUILD_UTC "unrecorded"
#endif
