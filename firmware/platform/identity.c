/*
 * Image identity (docs/spec/platform.md, "Image identity"): read by the ikarosu CLI from the .hfb.
 * IKAROSU_VERSION comes from the build (yy.mm.dd-<commit>, a tag name, or yy.mm.dd-dev).
 *
 * SPDX-License-Identifier: MIT
 */
#include "ikarosu_version.h"

__attribute__((used, section(".rodata.ikarosu_identity")))
const char ikarosu_identity[] = "IKAROSU|AHJX01|" IKAROSU_VERSION "|END";
