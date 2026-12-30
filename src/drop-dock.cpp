#include "drop-dock.hpp"
#include "position-dialog.hpp"

#include <obs-module.h>
#include <plugin-support.h>

#include <QActionGroup>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileInfo>
#include <QImageReader>
#include <QInputDialog>
#include <QLocale>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace {
constexpr int PREVIEW_SIZE = 480;
constexpr qint64 MAX_WEB_PIXELS = 100'000'000;
constexpr int PICTURE_CHECK_MS = 3000;
constexpr int VIDEO_PICTURE_CHECKS = 7; // Videos von langsamen Laufwerken brauchen länger
constexpr int RELEASE_DELAY_MS = 1000;
constexpr int UPDATE_DELAY_MS = 5000; // OBS erst in Ruhe starten lassen

QString text(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

QPixmap loadPreview(const QString &path)
{
	QImageReader reader(path);
	reader.setAutoTransform(true);
	const QSize size = reader.size();
	if (size.isValid() && (size.width() > PREVIEW_SIZE || size.height() > PREVIEW_SIZE))
		reader.setScaledSize(size.scaled(PREVIEW_SIZE, PREVIEW_SIZE, Qt::KeepAspectRatio));
	return QPixmap::fromImageReader(&reader);
}

// Ein kleiner Download kann ein Bild enthalten, das beim Öffnen mehrere
// Gigabyte Speicher belegt.
bool hasTooManyPixels(const QString &path)
{
	const QSize size = QImageReader(path).size();
	return size.isValid() && (qint64)size.width() * size.height() > MAX_WEB_PIXELS;
}

bool isFromBrowser(const QMimeData *mime)
{
	if (mime->hasHtml())
		return true;
	for (const QString &format : mime->formats()) {
		if (format.contains("UniformResourceLocator") || format.contains("x-moz-url"))
			return true;
	}
	return false;
}

// Webseiten können Links wie file://fremder-rechner/bild.png unterschieben.
// Schon die Frage, ob es die Datei gibt, würde Windows dort anmelden.
bool isNetworkPath(const QString &path)
{
	const QString clean = QDir::fromNativeSeparators(path);
#ifdef _WIN32
	return clean.size() < 3 || !clean.at(0).isLetter() || clean.at(1) != ':' || clean.at(2) != '/';
#else
	return clean.startsWith("//");
#endif
}
} // namespace

/* ------------------------------------------------------------------------- */

DropArea::DropArea(QWidget *parent) : QWidget(parent)
{
	setAcceptDrops(true);
	setMinimumSize(120, 80);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	// Sonst öffnet der Rechtsklick das Dock-Menü von OBS.
	setContextMenuPolicy(Qt::PreventContextMenu);
}

void DropArea::setContent(State state_, const QString &name_, const QPixmap &preview_)
{
	state = state_;
	name = name_;
	preview = preview_;
	message.clear();
	setCursor(state == State::Empty ? Qt::ArrowCursor : Qt::PointingHandCursor);
	setToolTip(state == State::Empty ? QString() : text("Dock.Clear"));
	update();
}

void DropArea::setPreview(const QPixmap &preview_)
{
	preview = preview_;
	update();
}

void DropArea::setMessage(const QString &message_)
{
	message = message_;
	update();
}

void DropArea::dragEnterEvent(QDragEnterEvent *event)
{
	if (!DropDock::isSupported(event->mimeData()))
		return;

	// Immer kopieren: Der Explorer darf die Datei nicht verschieben.
	event->setDropAction(Qt::CopyAction);
	event->accept();
	hovering = true;
	update();
}

void DropArea::dragMoveEvent(QDragMoveEvent *event)
{
	event->setDropAction(Qt::CopyAction);
	event->accept();
}

void DropArea::dragLeaveEvent(QDragLeaveEvent *)
{
	hovering = false;
	update();
}

void DropArea::dropEvent(QDropEvent *event)
{
	hovering = false;
	update();

	const QMimeData *mime = event->mimeData();
	if (!DropDock::isSupported(mime))
		return;

	event->setDropAction(Qt::CopyAction);
	event->accept();

	const QString path = DropDock::firstSupportedFile(mime);
	const QStringList urls = Downloader::candidates(mime);
	if (!path.isEmpty())
		emit fileDropped(path);
	else if (!urls.isEmpty())
		emit addressesDropped(urls);
	else
		emit imageDropped(qvariant_cast<QImage>(mime->imageData()));
}

void DropArea::mousePressEvent(QMouseEvent *event)
{
	pressed = event->button();
}

void DropArea::mouseReleaseEvent(QMouseEvent *event)
{
	const bool hit = event->button() == pressed && rect().contains(event->position().toPoint());
	pressed = Qt::NoButton;
	if (hit && event->button() == Qt::LeftButton)
		emit clicked();
	else if (hit && event->button() == Qt::RightButton)
		emit rightClicked();
}

void DropArea::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::SmoothPixmapTransform);

	const QColor live(220, 60, 60);
	const QColor ready(230, 170, 40);
	const QColor accent(70, 150, 255);

	QColor border = palette().color(QPalette::Disabled, QPalette::WindowText);
	if (hovering)
		border = accent;
	else if (state == State::Live || state == State::Next)
		border = live;
	else if (state == State::Ready)
		border = ready;

	const QRectF frame = QRectF(rect()).adjusted(2, 2, -2, -2);
	p.setPen(QPen(border, 2, state == State::Empty ? Qt::DashLine : Qt::SolidLine));
	p.setBrush(hovering ? QColor(70, 150, 255, 40) : QColor(0, 0, 0, 0));
	p.drawRoundedRect(frame, 6, 6);

	const int line = fontMetrics().height();
	QRect inner = rect().adjusted(8, 8, -8, -8);
	p.setPen(palette().color(QPalette::WindowText));

	if (state == State::Empty) {
		p.drawText(inner, Qt::AlignCenter | Qt::TextWordWrap, message.isEmpty() ? text("Dock.Empty") : message);
		return;
	}

	// In einem schmalen Dock braucht die Überschrift mehrere Zeilen.
	const int wrapped = Qt::AlignCenter | Qt::TextWordWrap;
	const QString title = text(state == State::Live   ? "Dock.Live"
				   : state == State::Next ? "Dock.Next"
							  : "Dock.Ready");
	const int titleHeight = qMin(fontMetrics().boundingRect(QRect(0, 0, inner.width(), 1000), wrapped, title).height(),
				     qMax(line, inner.height() / 2));
	const QRect head(inner.left(), inner.top(), inner.width(), titleHeight);
	const QRect foot(inner.left(), inner.bottom() - line + 1, inner.width(), line);
	const QRect middle = inner.adjusted(0, titleHeight + 4, 0, -(line + 4));

	p.setPen(state == State::Live ? live : ready);
	p.drawText(head, wrapped, title);
	p.setPen(palette().color(QPalette::WindowText));

	const QString shown = fontMetrics().elidedText(name, Qt::ElideMiddle, inner.width());
	if (!message.isEmpty()) {
		p.drawText(middle, Qt::AlignCenter | Qt::TextWordWrap, message);
		p.drawText(foot, Qt::AlignCenter, shown);
	} else if (!preview.isNull() && middle.height() > 10) {
		const QSize size = preview.size().scaled(middle.size(), Qt::KeepAspectRatio);
		QRect target(QPoint(0, 0), size);
		target.moveCenter(middle.center());
		p.drawPixmap(target, preview);
		p.drawText(foot, Qt::AlignCenter, shown);
	} else {
		p.drawText(middle, Qt::AlignCenter | Qt::TextWordWrap, shown);
	}
}

/* ------------------------------------------------------------------------- */

DropDock::DropDock(QWidget *parent)
	: QWidget(parent)
{
	settings.load();

	// Nach einem Wechsel der Auflösung sitzt der Rahmen woanders.
	videoReset.Connect(
		obs_get_signal_handler(), "video_reset",
		[](void *data, calldata_t *) {
			auto *self = static_cast<DropDock *>(data);
			QMetaObject::invokeMethod(self, [self] { self->applyRect(); }, Qt::QueuedConnection);
		},
		this);

	area = new DropArea(this);
	connect(area, &DropArea::fileDropped, this, &DropDock::openFile);
	connect(area, &DropArea::addressesDropped, this, &DropDock::openAddresses);
	connect(area, &DropArea::imageDropped, this, &DropDock::openImage);

	downloader = new Downloader(this);
	connect(downloader, &Downloader::progress, this, &DropDock::onProgress);
	connect(downloader, &Downloader::finished, this,
		[this](const QString &path, MediaKind kind, const QString &name) { open(path, kind, name, true); });
	connect(downloader, &Downloader::failed, this, &DropDock::onDownloadFailed);
	connect(area, &DropArea::clicked, this, &DropDock::onClick);
	connect(area, &DropArea::rightClicked, this, &DropDock::clear);

	updates = new UpdateCheck(this);
	connect(updates, &UpdateCheck::available, this, &DropDock::showUpdate);
	updateButton = new QPushButton(this);
	updateButton->setObjectName("updateButton");
	// Der Text darf das Dock nicht breiter machen.
	updateButton->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
	updateButton->hide();
	connect(updateButton, &QPushButton::clicked, this, [] { QDesktopServices::openUrl(QUrl(UpdateCheck::PAGE)); });
	QTimer::singleShot(UPDATE_DELAY_MS, this, &DropDock::checkForUpdates);

	auto *button = new QToolButton(this);
	button->setText(text("Menu.Button"));
	button->setPopupMode(QToolButton::InstantPopup);
	button->setToolButtonStyle(Qt::ToolButtonTextOnly);
	button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	auto *menu = new QMenu(button);
	buildMenu(menu);
	button->setMenu(menu);

	pictureCheck = new QTimer(this);
	pictureCheck->setSingleShot(true);
	pictureCheck->setInterval(PICTURE_CHECK_MS);
	connect(pictureCheck, &QTimer::timeout, this, &DropDock::checkPicture);

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->addWidget(area, 1);
	layout->addWidget(button);
	layout->addWidget(updateButton);

	refresh();
}

DropDock::~DropDock()
{
	shutdown();
}

std::unique_ptr<Overlay> DropDock::createOverlay()
{
	auto overlay = std::make_unique<Overlay>([this](OBSWeakSource ended) {
		// Kommt aus einem OBS-Thread, deshalb in den UI-Thread wechseln.
		QMetaObject::invokeMethod(this, [this, ended] { onEnded(ended); }, Qt::QueuedConnection);
	});
	overlay->setRect(settings.rect);
	overlay->setAudioMode(settings.audioMode);
	overlay->setVolume(settings.volumeDb);
	return overlay;
}

// Nimmt die Datei sofort vom Stream, gibt sie aber erst später frei: Der
// Audiomixer von OBS fragt kurz danach noch einmal nach der Quelle.
void DropDock::retire(Entry &entry)
{
	if (entry.overlay) {
		entry.overlay->hide();
		const Overlay *old = entry.overlay.get();
		retired.push_back(std::move(entry.overlay));
		QTimer::singleShot(RELEASE_DELAY_MS, this, [this, old] {
			retired.erase(std::remove_if(retired.begin(), retired.end(),
						     [old](const auto &item) { return item.get() == old; }),
				      retired.end());
		});
	}
	entry = {};
}

void DropDock::applyRect()
{
	for (Entry *entry : {&shown, &waiting}) {
		if (entry->overlay)
			entry->overlay->setRect(settings.rect);
	}
}

// Diese Dateien darf der Downloader beim Aufräumen nicht löschen.
QStringList DropDock::filesInUse() const
{
	QStringList files;
	for (const Entry *entry : {&shown, &waiting}) {
		if (entry->overlay)
			files.append(entry->path);
	}
	return files;
}

MediaKind DropDock::kindOf(const QString &path)
{
	static const QStringList images = {"bmp", "tga", "png", "jpeg", "jpg", "gif", "psd", "webp", "avif",
#ifdef _WIN32
					   "jxr",
#endif
	};
	static const QStringList videos = {"mp4", "m4v", "mov", "mkv", "webm", "avi", "flv",
					   "ts",  "mxf", "mpg", "mpeg", "wmv"};

	const QString suffix = QFileInfo(path).suffix().toLower();
	if (images.contains(suffix))
		return MediaKind::Image;
	if (videos.contains(suffix))
		return MediaKind::Video;
	return MediaKind::None;
}

QString DropDock::firstSupportedFile(const QMimeData *mime)
{
	if (!mime || !mime->hasUrls())
		return {};

	const bool fromBrowser = isFromBrowser(mime);
	for (const QUrl &url : mime->urls()) {
		if (!url.isLocalFile())
			continue;
		const QString path = url.toLocalFile();
		if (fromBrowser && isNetworkPath(path))
			continue;
		if (kindOf(path) != MediaKind::None && QFileInfo(path).isFile())
			return path;
	}
	return {};
}

bool DropDock::isSupported(const QMimeData *mime)
{
	return !firstSupportedFile(mime).isEmpty() || !Downloader::candidates(mime).isEmpty() ||
	       (mime && mime->hasImage());
}

void DropDock::openFile(const QString &path)
{
	downloader->abort();
	open(path, kindOf(path), QFileInfo(path).fileName(), false);
}

// Was gerade live ist, bleibt stehen, bis der Download fertig ist.
void DropDock::openAddresses(const QStringList &urls)
{
	downloader->start(urls, filesInUse());
	onProgress(-1);
}

void DropDock::openImage(const QImage &image)
{
	downloader->abort();
	const QString path = image.isNull() ? QString() : downloader->saveImage(image, filesInUse());
	if (path.isEmpty())
		area->setMessage(text("Error.Download"));
	else
		open(path, MediaKind::Image, text("Browser.Image"), true);
}

void DropDock::onProgress(int percent)
{
	area->setMessage(percent < 0 ? text("Browser.Loading") : text("Browser.LoadingPercent").arg(percent));
}

void DropDock::onDownloadFailed(Downloader::Error error)
{
	switch (error) {
	case Downloader::Error::Network:
		area->setMessage(text("Error.Download"));
		break;
	case Downloader::Error::NotMedia:
		area->setMessage(text("Error.NotMedia"));
		break;
	case Downloader::Error::TooLarge:
		area->setMessage(text("Error.TooLarge"));
		break;
	}
}

void DropDock::open(const QString &path, MediaKind kind, const QString &name, bool fromWeb)
{
	const bool refused = fromWeb && kind == MediaKind::Image && hasTooManyPixels(path);
	std::unique_ptr<Overlay> overlay = createOverlay();
	if (refused || !overlay->prepare(path.toStdString(), kind, settings.loopVideos, fromWeb)) {
		refresh();
		area->setMessage(text("Error.Open").arg(name));
		return;
	}

	retire(waiting);
	waiting = {std::move(overlay), path, name, kind == MediaKind::Image ? loadPreview(path) : QPixmap()};

	if (settings.instantLive) {
		goLive();
	} else {
		refresh();
		searchPreview(waiting);
	}
}

void DropDock::onClick()
{
	if (downloader->isActive()) {
		// Bricht nur den Download ab, das laufende Bild bleibt.
		downloader->abort();
		refresh();
	} else if (isWaiting()) {
		goLive();
	} else if (isLive()) {
		clear();
	}
}

// Erst das Neue zeigen, dann das Alte wegnehmen, damit keine Lücke entsteht.
void DropDock::goLive()
{
	if (!waiting.overlay->show()) {
		const QString failed = waiting.name;
		retire(waiting);
		refresh();
		area->setMessage(text("Error.Open").arg(failed));
		return;
	}

	retire(shown);
	shown = std::move(waiting);
	waiting = {};
	refresh();
	if (!shown.search && shown.preview.isNull())
		searchPreview(shown);
	pictureChecks = 0;
	pictureCheck->start();
}

void DropDock::clear()
{
	downloader->abort();
	retire(waiting);
	removeShown();
}

void DropDock::shutdown()
{
	clear();
	retired.clear();
	videoReset.Disconnect();
}

// Entfernt nur, was live ist. Wartendes und ein laufender Download bleiben.
void DropDock::removeShown()
{
	pictureCheck->stop();
	retire(shown);
	refresh();
	if (downloader->isActive())
		onProgress(-1);
}

void DropDock::onEnded(const OBSWeakSource &ended)
{
	const bool live = shown.overlay && shown.overlay->isCurrent(ended);
	if (!live && !(waiting.overlay && waiting.overlay->isCurrent(ended)))
		return;

	const Entry &entry = live ? shown : waiting;
	const bool broken = !entry.overlay->couldOpen();
	const QString name = entry.name;
	if (live) {
		removeShown();
	} else if (broken) {
		retire(waiting);
		refresh();
	}
	if (broken)
		area->setMessage(text("Error.Open").arg(name));
}

void DropDock::refresh()
{
	if (isWaiting())
		area->setContent(isLive() ? DropArea::State::Next : DropArea::State::Ready, waiting.name, waiting.preview);
	else if (isLive())
		area->setContent(DropArea::State::Live, shown.name, shown.preview);
	else
		area->setContent(DropArea::State::Empty, {}, {});
}

void DropDock::searchPreview(Entry &entry)
{
	const OBSSource video = entry.overlay->previewSource();
	if (!video)
		return;

	const int id = ++lastSearch;
	entry.searchId = id;
	entry.search = std::make_unique<VideoPreview>(video, PREVIEW_SIZE, [this, id](const QImage &image) {
		// Kommt aus dem Grafik-Thread, deshalb in den UI-Thread wechseln.
		QMetaObject::invokeMethod(this, [this, id, image] { showPreview(id, image); }, Qt::QueuedConnection);
	});
}

void DropDock::showPreview(int searchId, const QImage &image)
{
	for (Entry *entry : {&shown, &waiting}) {
		// Das Video kann inzwischen schon ersetzt oder entfernt sein.
		if (!entry->search || entry->searchId != searchId)
			continue;
		entry->search.reset();
		entry->preview = QPixmap::fromImage(image);
	}
	// Nicht refresh: Das würde eine Meldung oder Ladeanzeige löschen.
	area->setPreview(isWaiting() ? waiting.preview : shown.preview);
}

// Kaputte Bilder melden keinen Fehler, sie haben nur keine Bildgröße.
void DropDock::checkPicture()
{
	if (!isLive() || shown.overlay->hasPicture())
		return;
	if (shown.overlay->isVideo() && ++pictureChecks < VIDEO_PICTURE_CHECKS) {
		pictureCheck->start();
		return;
	}

	obs_log(LOG_WARNING, "file has no picture, removing overlay");
	const QString failed = shown.name;
	removeShown();
	area->setMessage(text("Error.Open").arg(failed));
}

void DropDock::editPosition()
{
	obs_video_info ovi;
	if (!obs_get_video_info(&ovi))
		return;

	PositionDialog dialog(QSize((int)ovi.base_width, (int)ovi.base_height), settings.rect, this);
	if (dialog.exec() != QDialog::Accepted)
		return;

	settings.rect = dialog.rect();
	settings.save();
	applyRect();
}

void DropDock::editVolume()
{
	bool ok = false;
	const double db = QInputDialog::getDouble(this, text("Volume.Title"), text("Volume.Hint"), settings.volumeDb,
						  Settings::MIN_DB, Settings::MAX_DB, 1, &ok, Qt::WindowFlags(), 0.5);
	if (!ok)
		return;

	settings.volumeDb = db;
	settings.save();
	for (Entry *entry : {&shown, &waiting}) {
		if (entry->overlay)
			entry->overlay->setVolume(db);
	}
	updateVolumeText();
}

void DropDock::updateVolumeText()
{
	volumeAction->setText(text("Menu.Volume").arg(QLocale().toString(settings.volumeDb, 'f', 1)));
}

void DropDock::checkForUpdates()
{
	if (!settings.checkUpdates)
		return;

	QString address = UpdateCheck::API;
	updates->start(address, PLUGIN_VERSION);
}

void DropDock::showUpdate(const QString &version)
{
	// Kann eintreffen, nachdem die Suche abgeschaltet wurde.
	if (!settings.checkUpdates)
		return;
	updateButton->setText(text("Update.Available").arg(version));
	updateButton->setToolTip(UpdateCheck::PAGE);
	updateButton->show();
}

void DropDock::buildMenu(QMenu *menu)
{
	menu->addAction(text("Menu.Position"), this, &DropDock::editPosition);
	menu->addSeparator();

	auto *approve = menu->addAction(text("Menu.Approve"));
	approve->setCheckable(true);
	approve->setChecked(!settings.instantLive);
	connect(approve, &QAction::toggled, this, [this](bool on) {
		settings.instantLive = !on;
		settings.save();
	});

	auto *loop = menu->addAction(text("Menu.Loop"));
	loop->setCheckable(true);
	loop->setChecked(settings.loopVideos);
	connect(loop, &QAction::toggled, this, [this](bool on) {
		settings.loopVideos = on;
		settings.save();
		for (Entry *entry : {&shown, &waiting}) {
			if (entry->overlay)
				entry->overlay->setLoop(on);
		}
	});

	menu->addSeparator();
	volumeAction = menu->addAction(QString(), this, &DropDock::editVolume);
	volumeAction->setObjectName("volumeAction");
	updateVolumeText();

	auto *audio = menu->addMenu(text("Menu.Audio"));
	auto *group = new QActionGroup(audio);
	const std::pair<const char *, AudioMode> modes[] = {
		{"Audio.StreamOnly", AudioMode::StreamOnly},
		{"Audio.StreamAndMonitor", AudioMode::StreamAndMonitor},
		{"Audio.MonitorOnly", AudioMode::MonitorOnly},
	};
	for (const auto &[key, mode] : modes) {
		auto *action = audio->addAction(text(key));
		action->setCheckable(true);
		action->setChecked(settings.audioMode == mode);
		group->addAction(action);
		connect(action, &QAction::triggered, this, [this, mode = mode] {
			settings.audioMode = mode;
			settings.save();
			for (Entry *entry : {&shown, &waiting}) {
				if (entry->overlay)
					entry->overlay->setAudioMode(mode);
			}
		});
	}

	menu->addSeparator();
	auto *search = menu->addAction(text("Menu.Updates"));
	search->setCheckable(true);
	search->setChecked(settings.checkUpdates);
	connect(search, &QAction::toggled, this, [this](bool on) {
		settings.checkUpdates = on;
		settings.save();
		if (on)
			checkForUpdates();
		else
			updateButton->hide();
	});
}
