#pragma once

#include "overlay.hpp"

struct Settings {
	OverlayRect rect;
	bool instantLive = true;
	bool loopVideos = false;
	AudioMode audioMode = AudioMode::StreamOnly;
	double volumeDb = 0.0;
	bool checkUpdates = true;

	static constexpr double MIN_DB = -60.0;
	static constexpr double MAX_DB = 0.0;

	void load();
	bool save() const;
};
