/*
 * The product's own name and version (the fork's brand; the boot logo: assets/logo/promod_logo.png), shown in GLOBAL >
 * SISTEMA. Its own numbering, semantic (X.Y.Z), bumped by hand on a release; the waveod base it is built on keeps
 * its own (WAVEOD_VERSION, cmake/version.cmake), shown beside it and sent in the editor protocol's INFO, which
 * the PC tools read.
 */
#pragma once

#define BRAND_NAME      "ProMod"
#define BRAND_UPPER     "PROMOD"         /* where the screens write values in upper case */
#define BRAND_VERSION   "1.11.0"
