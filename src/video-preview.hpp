// Sucht in einem laufenden Video ein Bild für die Vorschau im Dock. Viele
// Videos fangen schwarz an, deshalb zählt erst ein Bild, auf dem etwas zu
// sehen ist.
#pragma once

#include <obs.hpp>

#include <QImage>

#include <functional>

class VideoPreview {
public:
	// Wird aus dem Grafik-Thread von OBS aufgerufen, höchstens einmal.
	using FoundCallback = std::function<void(const QImage &)>;

	// maxSize: längste Seite des Bildes in Pixeln
	VideoPreview(obs_source_t *video, int maxSize, FoundCallback onFound);
	~VideoPreview();

	VideoPreview(const VideoPreview &) = delete;
	VideoPreview &operator=(const VideoPreview &) = delete;

private:
	static void tick(void *param, float seconds);
	void step(float seconds);
	bool draw();
	void requestPicture();
	void readPicture();

	OBSSource video;
	int maxSize;
	FoundCallback onFound;
	gs_texrender_t *render = nullptr;
	gs_stagesurf_t *stage = nullptr; // gesetzt, solange ein Bild unterwegs ist
	QImage best;
	double bestShare = -1.0;
	double elapsed = 0.0;
	double next;
	bool finished = false;
};
