#include "video-preview.hpp"

#include <cstring>
#include <utility>

namespace {
constexpr double FIRST_SECONDS = 1.0; // vorher blenden viele Videos noch ein
constexpr double STEP_SECONDS = 1.0;
constexpr double LIMIT_SECONDS = 10.0;
constexpr int BRIGHT = 40;             // Helligkeit (0-255), ab der man etwas erkennt
constexpr double BRIGHT_SHARE = 0.02; // so viel vom Bild muss mindestens hell sein

double brightShare(const QImage &image)
{
	qint64 bright = 0;
	for (int y = 0; y < image.height(); y++) {
		const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
		for (int x = 0; x < image.width(); x++)
			bright += qGray(line[x]) * qAlpha(line[x]) / 255 > BRIGHT;
	}
	return (double)bright / ((double)image.width() * image.height());
}
} // namespace

VideoPreview::VideoPreview(obs_source_t *video_, int maxSize_, FoundCallback onFound_)
	: video(video_),
	  maxSize(maxSize_),
	  onFound(std::move(onFound_)),
	  next(FIRST_SECONDS)
{
	obs_add_tick_callback(tick, this);
}

VideoPreview::~VideoPreview()
{
	// Danach läuft tick garantiert nicht mehr.
	obs_remove_tick_callback(tick, this);

	obs_enter_graphics();
	gs_stagesurface_destroy(stage);
	gs_texrender_destroy(render);
	obs_leave_graphics();
}

void VideoPreview::tick(void *param, float seconds)
{
	auto *self = static_cast<VideoPreview *>(param);
	if (!self->finished)
		self->step(seconds);
}

void VideoPreview::step(float seconds)
{
	obs_enter_graphics();
	// Erst beim nächsten Mal abholen, damit der Stream nicht auf die
	// Grafikkarte warten muss.
	if (stage)
		readPicture();
	if (draw()) {
		elapsed += seconds;
		if (elapsed >= next) {
			requestPicture();
			next += STEP_SECONDS;
		}
	}
	obs_leave_graphics();

	if (best.isNull() || (bestShare < BRIGHT_SHARE && elapsed < LIMIT_SECONDS))
		return;
	finished = true;
	onFound(best);
}

// Muss bei jedem Durchlauf zeichnen: Nur dabei übernimmt OBS das neue Bild
// eines Videos, das nicht auf dem Stream ist.
bool VideoPreview::draw()
{
	const uint32_t cx = obs_source_get_width(video);
	const uint32_t cy = obs_source_get_height(video);
	if (!cx || !cy)
		return false;

	QSize size((int)cx, (int)cy);
	if (size.width() > maxSize || size.height() > maxSize)
		size = size.scaled(maxSize, maxSize, Qt::KeepAspectRatio).expandedTo(QSize(1, 1));

	if (!render)
		render = gs_texrender_create(GS_BGRA, GS_ZS_NONE);
	gs_texrender_reset(render);
	if (!gs_texrender_begin(render, (uint32_t)size.width(), (uint32_t)size.height()))
		return false;

	vec4 zero;
	vec4_zero(&zero);
	gs_clear(GS_CLEAR_COLOR, &zero, 0.0f, 0);
	gs_ortho(0.0f, (float)cx, 0.0f, (float)cy, -100.0f, 100.0f);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
	obs_source_video_render(video);
	gs_blend_state_pop();
	gs_texrender_end(render);
	return true;
}

void VideoPreview::requestPicture()
{
	gs_texture_t *texture = gs_texrender_get_texture(render);
	if (!texture)
		return;
	stage = gs_stagesurface_create(gs_texture_get_width(texture), gs_texture_get_height(texture), GS_BGRA);
	if (stage)
		gs_stage_texture(stage, texture);
}

void VideoPreview::readPicture()
{
	QImage image((int)gs_stagesurface_get_width(stage), (int)gs_stagesurface_get_height(stage), QImage::Format_ARGB32);
	uint8_t *data = nullptr;
	uint32_t linesize = 0;
	if (!image.isNull() && gs_stagesurface_map(stage, &data, &linesize)) {
		for (int y = 0; y < image.height(); y++)
			memcpy(image.scanLine(y), data + (size_t)y * linesize, (size_t)image.width() * 4);
		gs_stagesurface_unmap(stage);

		const double share = brightShare(image);
		if (share > bestShare) {
			best = image;
			bestShare = share;
		}
	}
	gs_stagesurface_destroy(stage);
	stage = nullptr;
}
