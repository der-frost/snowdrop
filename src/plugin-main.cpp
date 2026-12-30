/*
snowdrop - Bild oder Video schnell auf den Stream schieben
Copyright (C) 2026 der-frost

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License along
with this program. If not, see <https://www.gnu.org/licenses/>
*/

#include "drop-dock.hpp"

#include <obs-module.h>
#include <obs-frontend-api.h>
#include <plugin-support.h>

#include <QPointer>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("snowdrop", "en-US")

namespace {
constexpr const char *DOCK_ID = "snowdrop-dock";

// Gehört dem Hauptfenster von OBS, QPointer merkt, wenn es weg ist.
QPointer<DropDock> dock;

void onFrontendEvent(enum obs_frontend_event event, void *)
{
	if (!dock)
		return;

	switch (event) {
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING:
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP:
	case OBS_FRONTEND_EVENT_SCRIPTING_SHUTDOWN:
		dock->clear();
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		dock->shutdown();
		break;
	default:
		break;
	}
}
} // namespace

bool obs_module_load(void)
{
	auto *widget = new DropDock;
	if (!obs_frontend_add_dock_by_id(DOCK_ID, obs_module_text("Dock.Title"), widget)) {
		delete widget;
		obs_log(LOG_ERROR, "dock could not be added");
		return false;
	}

	dock = widget;
	obs_frontend_add_event_callback(onFrontendEvent, nullptr);
	obs_log(LOG_INFO, "plugin loaded (version %s)", PLUGIN_VERSION);
	return true;
}

void obs_module_unload(void)
{
	obs_frontend_remove_event_callback(onFrontendEvent, nullptr);
	obs_log(LOG_INFO, "plugin unloaded");
}
