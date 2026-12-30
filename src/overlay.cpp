#include "overlay.hpp"

#include <obs-module.h>
#include <plugin-support.h>

#include <utility>

namespace {
// OBS zeichnet die Ausgabekanäle aufsteigend: 0 ist die Szene, 1-6 sind die
// globalen Audiogeräte. Der höchste freie Kanal liegt damit ganz oben.
constexpr int HIGHEST_CHANNEL = MAX_CHANNELS - 1;
constexpr int LOWEST_CHANNEL = 10;
constexpr uint32_t ALL_MIXERS = 0x3F;

// Abspiellisten wie DASH oder HLS können auf andere Dateien des Rechners
// verweisen. Heruntergeladenes darf nur ein echtes Video sein.
constexpr const char *WEB_FORMATS = "format_whitelist=mov,matroska,avi,flv";

int findFreeChannel()
{
	for (int i = HIGHEST_CHANNEL; i >= LOWEST_CHANNEL; i--) {
		OBSSourceAutoRelease used = obs_get_output_source((uint32_t)i);
		if (!used)
			return i;
	}
	return -1;
}
} // namespace

Overlay::Overlay(EndedCallback onEnded_) : onEnded(std::move(onEnded_)) {}

Overlay::~Overlay()
{
	hide();
}

bool Overlay::prepare(const std::string &path, MediaKind kind_, bool loop, bool fromWeb)
{
	OBSDataAutoRelease settings = obs_data_create();
	const char *id = nullptr;

	if (kind_ == MediaKind::Image) {
		id = "image_source";
		obs_data_set_string(settings, "file", path.c_str());
	} else if (kind_ == MediaKind::Video) {
		id = "ffmpeg_source";
		obs_data_set_bool(settings, "is_local_file", true);
		obs_data_set_string(settings, "local_file", path.c_str());
		obs_data_set_bool(settings, "looping", loop);
		obs_data_set_bool(settings, "restart_on_activate", true);
		obs_data_set_bool(settings, "clear_on_media_end", true);
		if (fromWeb)
			obs_data_set_string(settings, "ffmpeg_options", WEB_FORMATS);
	} else {
		return false;
	}

	source = obs_source_create_private(id, obs_module_text("Dock.Title"), settings);
	if (!source) {
		obs_log(LOG_ERROR, "could not create source of type %s", id);
		return false;
	}

	scene = obs_scene_create_private("snowdrop overlay");
	item = scene ? obs_scene_add(scene, source) : nullptr;
	if (!item) {
		obs_log(LOG_ERROR, "could not create overlay scene");
		scene = nullptr;
		source = nullptr;
		return false;
	}

	kind = kind_;
	applyRect();
	applyVolume();

	if (kind == MediaKind::Video) {
		signal_handler_connect(obs_source_get_signal_handler(source), "media_ended", mediaEnded, this);
		// Eine kaputte Datei kann schon vor dem Verbinden gescheitert sein.
		if (obs_source_media_get_state(source) == OBS_MEDIA_STATE_ENDED && onEnded)
			onEnded(OBSGetWeakRef(source));
	}

	return true;
}

bool Overlay::show()
{
	if (!source)
		return false;
	if (isLive())
		return true;

	int free = findFreeChannel();
	if (free < 0) {
		obs_log(LOG_ERROR, "no free output channel");
		return false;
	}

	// Mithören erst jetzt einschalten, vorher spielt nichts.
	applyAudioMode();
	applyRect();

	channel = free;
	obs_set_output_source((uint32_t)channel, obs_scene_get_source(scene));
	showInMixer(true);
	obs_log(LOG_INFO, "overlay visible on channel %d", channel);
	return true;
}

void Overlay::hide()
{
	if (source && kind == MediaKind::Video)
		signal_handler_disconnect(obs_source_get_signal_handler(source), "media_ended", mediaEnded, this);

	showInMixer(false);

	if (isLive()) {
		// Beim Wechsel der Szenensammlung leert OBS alle Kanäle selbst.
		// Nur entfernen, was wirklich noch von uns ist.
		OBSSourceAutoRelease current = obs_get_output_source((uint32_t)channel);
		if (current && current == obs_scene_get_source(scene))
			obs_set_output_source((uint32_t)channel, nullptr);
		obs_log(LOG_INFO, "overlay removed");
	}

	channel = -1;
}

void Overlay::setRect(const OverlayRect &rect_)
{
	rect = rect_;
	applyRect();
}

void Overlay::setAudioMode(AudioMode mode)
{
	audioMode = mode;
	if (isLive())
		applyAudioMode();
}

void Overlay::setVolume(double db)
{
	volumeDb = db;
	applyVolume();
}

void Overlay::setLoop(bool loop)
{
	if (!source || kind != MediaKind::Video)
		return;

	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_bool(settings, "looping", loop);
	obs_source_update(source, settings);
}

bool Overlay::isCurrent(const OBSWeakSource &weak) const
{
	return source && obs_weak_source_references_source(weak, source);
}

bool Overlay::hasPicture() const
{
	return source && obs_source_get_width(source) > 0 && obs_source_get_height(source) > 0;
}

// Lässt sich eine Datei nicht öffnen, meldet OBS nur ein sofortiges Ende.
bool Overlay::couldOpen() const
{
	return source && obs_source_media_get_duration(source) != 0;
}

// Live reicht das laufende Video. Sonst spielt eine zweite, stumme Kopie den
// Anfang ab, damit das wartende Video beim Klick von vorne beginnt.
OBSSource Overlay::previewSource() const
{
	if (!source || kind != MediaKind::Video)
		return nullptr;
	if (isLive())
		return source.Get();

	OBSDataAutoRelease original = obs_source_get_settings(source);
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_bool(settings, "is_local_file", true);
	for (const char *key : {"local_file", "ffmpeg_options"})
		obs_data_set_string(settings, key, obs_data_get_string(original, key));
	// Läuft sofort los, auch ohne auf dem Stream zu sein.
	obs_data_set_bool(settings, "restart_on_activate", false);
	// Bei ganz kurzen Videos bleibt das letzte Bild stehen.
	obs_data_set_bool(settings, "clear_on_media_end", false);

	OBSSourceAutoRelease copy = obs_source_create_private("ffmpeg_source", "snowdrop preview", settings);
	if (copy) {
		obs_source_set_audio_mixers(copy, 0);
		obs_source_set_muted(copy, true);
	}
	return copy.Get();
}

void Overlay::applyRect()
{
	if (!item)
		return;

	obs_video_info ovi;
	if (!obs_get_video_info(&ovi))
		return;

	vec2 pos;
	vec2 size;
	vec2_set(&pos, (float)(rect.x * ovi.base_width), (float)(rect.y * ovi.base_height));
	vec2_set(&size, (float)(rect.w * ovi.base_width), (float)(rect.h * ovi.base_height));

	obs_sceneitem_set_alignment(item, OBS_ALIGN_LEFT | OBS_ALIGN_TOP);
	obs_sceneitem_set_pos(item, &pos);
	obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
	obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
	obs_sceneitem_set_bounds(item, &size);
}

void Overlay::applyAudioMode()
{
	if (!source || kind != MediaKind::Video)
		return;

	// OBS 33 kennt "nur mithören" nicht mehr als eigenen Modus. Ohne
	// Tonspuren landet der Ton nicht im Stream, das Mithören läuft weiter.
	obs_source_set_audio_mixers(source, audioMode == AudioMode::MonitorOnly ? 0 : ALL_MIXERS);
	obs_source_set_monitoring_enabled(source, audioMode != AudioMode::StreamOnly);
}

void Overlay::applyVolume()
{
	if (source && kind == MediaKind::Video)
		obs_source_set_volume(source, obs_db_to_mul((float)volumeDb));
}

// Der Audiomixer erfährt nur von öffentlichen Quellen. Eine öffentliche Quelle
// würde aber in der Szenensammlung gespeichert und in der Quellenauswahl
// auftauchen. Deshalb bleibt sie privat, und der Mixer bekommt die Meldungen
// von hier. Nie doppelt senden: Der Mixer würde einen zweiten Regler anlegen.
void Overlay::showInMixer(bool visible)
{
	if (inMixer == visible || !source || kind != MediaKind::Video)
		return;
	inMixer = visible;

	calldata_t cd;
	uint8_t stack[128];
	calldata_init_fixed(&cd, stack, sizeof(stack));
	calldata_set_ptr(&cd, "source", source.Get());
	signal_handler_signal(obs_get_signal_handler(), visible ? "source_audio_activate" : "source_remove", &cd);
}

void Overlay::mediaEnded(void *data, calldata_t *cd)
{
	auto *self = static_cast<Overlay *>(data);
	auto *ended = static_cast<obs_source_t *>(calldata_ptr(cd, "source"));
	if (ended && self->onEnded)
		self->onEnded(OBSGetWeakRef(ended));
}
