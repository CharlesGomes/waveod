/*
 * Start-up animation with the ProMod logo (assets/logo/promod_logo.png, cut into its pieces by tools/mkimages.py):
 * the mark is uncovered from left to right, the name rises into place, a tagline (when the logo has one) lights
 * up, then the home screen fades in. About 2.5 s; any control or touch skips it. The audio runs from the start, under it.
 */
#pragma once

/* Build and show the animation (call once the screens exist). */
void boot_start(void);

/* 1 while the animation is on screen. */
int boot_running(void);

/* Call every UI tick; returns 1 once, when the animation is over and `next` must be shown. */
int boot_done(void);

/* Cut it short (a control was used). */
void boot_skip(void);
