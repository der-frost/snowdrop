#include "settings.hpp"

#include <obs-module.h>
#include <util/platform.h>
#include <util/util.hpp>
#include <plugin-support.h>

#include <algorithm>

namespace {
constexpr double MIN_SIZE = 0.01;
} // namespace

void Settings::load()
{
	BPtr<char> path = obs_module_config_path("settings.json");
	// Die ersten Testversionen hießen obs-bild.
	if (path && !os_file_exists(path))
		path = obs_module_config_path("../obs-bild/settings.json");
	if (!path || !os_file_exists(path))
		return;

	OBSDataAutoRelease data = obs_data_create_from_json_file_safe(path, "bak");
	if (!data) {
		obs_log(LOG_WARNING, "settings could not be read, using defaults");
		return;
	}

	const Settings defaults;
	obs_data_set_default_double(data, "x", defaults.rect.x);
	obs_data_set_default_double(data, "y", defaults.rect.y);
	obs_data_set_default_double(data, "w", defaults.rect.w);
	obs_data_set_default_double(data, "h", defaults.rect.h);
	obs_data_set_default_bool(data, "instant_live", defaults.instantLive);
	obs_data_set_default_bool(data, "loop_videos", defaults.loopVideos);
	obs_data_set_default_int(data, "audio_mode", (int)defaults.audioMode);
	obs_data_set_default_double(data, "volume_db", defaults.volumeDb);
	obs_data_set_default_bool(data, "check_updates", defaults.checkUpdates);

	// Auch bei kaputten Werten muss das Bild auf der Fläche liegen.
	rect.w = std::clamp(obs_data_get_double(data, "w"), MIN_SIZE, 1.0);
	rect.h = std::clamp(obs_data_get_double(data, "h"), MIN_SIZE, 1.0);
	rect.x = std::clamp(obs_data_get_double(data, "x"), 0.0, 1.0 - rect.w);
	rect.y = std::clamp(obs_data_get_double(data, "y"), 0.0, 1.0 - rect.h);
	instantLive = obs_data_get_bool(data, "instant_live");
	loopVideos = obs_data_get_bool(data, "loop_videos");
	audioMode = (AudioMode)std::clamp((int)obs_data_get_int(data, "audio_mode"), 0, 2);
	volumeDb = std::clamp(obs_data_get_double(data, "volume_db"), MIN_DB, MAX_DB);
	checkUpdates = obs_data_get_bool(data, "check_updates");
}

bool Settings::save() const
{
	BPtr<char> dir = obs_module_config_path("");
	BPtr<char> path = obs_module_config_path("settings.json");
	if (!dir || !path)
		return false;

	OBSDataAutoRelease data = obs_data_create();
	obs_data_set_double(data, "x", rect.x);
	obs_data_set_double(data, "y", rect.y);
	obs_data_set_double(data, "w", rect.w);
	obs_data_set_double(data, "h", rect.h);
	obs_data_set_bool(data, "instant_live", instantLive);
	obs_data_set_bool(data, "loop_videos", loopVideos);
	obs_data_set_int(data, "audio_mode", (int)audioMode);
	obs_data_set_double(data, "volume_db", volumeDb);
	obs_data_set_bool(data, "check_updates", checkUpdates);

	if (os_mkdirs(dir) == MKDIR_ERROR || !obs_data_save_json_safe(data, path, "tmp", "bak")) {
		obs_log(LOG_ERROR, "settings could not be saved");
		return false;
	}
	return true;
}
