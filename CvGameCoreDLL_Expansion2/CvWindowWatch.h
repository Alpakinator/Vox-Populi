#pragma once

#ifndef CV_WINDOW_WATCH_H
#define CV_WINDOW_WATCH_H

#ifdef WIN32
// Borderless fullscreen in the modpack, and the game window kept on its monitor under Wine: see CvWindowWatch.cpp.
// wszConfigIni is the user's config.ini (the game's display settings are beside it), or NULL.
void StartWindowWatch(const wchar_t* wszConfigIni);
// Before the DLL unloads
void StopWindowWatch();
#endif // WIN32

#endif // CV_WINDOW_WATCH_H
