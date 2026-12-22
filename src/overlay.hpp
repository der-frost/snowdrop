// Zeigt genau eine Datei (Bild oder Video) über allen Szenen an.
// Nur libobs, kein Qt-Widget-Code.
#pragma once

#include <obs.hpp>

#include <functional>
#include <string>

enum class MediaKind { None, Image, Video };

enum class AudioMode {
	StreamOnly = 0,
	StreamAndMonitor = 1,
	MonitorOnly = 2,
};

// Anteile der Stream-Fläche (0..1), damit die Position auch nach einem
// Wechsel der Auflösung stimmt.
struct OverlayRect {
	double x = 0.25;
	double y = 0.25;
	double w = 0.5;
	double h = 0.5;
};

class Overlay {
public:
	// Wird aus einem OBS-Thread aufgerufen, nicht aus dem UI-Thread.
	using EndedCallback = std::function<void(OBSWeakSource)>;

	explicit Overlay(EndedCallback onEnded);
	~Overlay();

	Overlay(const Overlay &) = delete;
	Overlay &operator=(const Overlay &) = delete;

	// Lädt die Datei, zeigt sie aber noch nicht. Ersetzt eine vorhandene.
	bool prepare(const std::string &path, MediaKind kind, bool loop);
	// Legt die vorbereitete Datei auf den Stream.
	bool show();
	void clear();

	void setRect(const OverlayRect &rect);
	void setAudioMode(AudioMode mode);
	// Startlautstärke in dB, gilt auch für ein gerade laufendes Video.
	void setVolume(double db);
	void setLoop(bool loop);

	bool isLoaded() const { return source != nullptr; }
	bool isLive() const { return channel >= 0; }
	bool isCurrent(const OBSWeakSource &weak) const;
	bool hasPicture() const;

private:
	static void mediaEnded(void *data, calldata_t *cd);
	void applyRect();
	void applyAudioMode();
	void applyVolume();
	void showInMixer(bool visible);

	EndedCallback onEnded;
	OverlayRect rect;
	AudioMode audioMode = AudioMode::StreamOnly;
	MediaKind kind = MediaKind::None;
	OBSSourceAutoRelease source;
	OBSSceneAutoRelease scene;
	obs_sceneitem_t *item = nullptr; // gehört der Szene
	int channel = -1;
	double volumeDb = 0.0;
	bool inMixer = false;
};
