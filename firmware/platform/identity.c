/*
 * Image identity (archived-docs/20261202/spec/platform.md, "Image identity"): read by the ikarosu CLI from the .hfb.
 * IKAROSU_VERSION comes from the build: firmware/VERSION and the commit, e.g. 1.0.0-abc1234 (build.sh).
 *
 * SPDX-License-Identifier: MIT
 */
#include "ikarosu_version.h"

__attribute__((used, section(".rodata.ikarosu_identity")))
const char ikarosu_identity[] = "IKAROSU|AHJX01|" IKAROSU_VERSION "|END";
