#include "position-dialog.hpp"

#include <obs-module.h>

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>

namespace {
constexpr double HANDLE = 10.0;
constexpr double MIN_PIXELS = 16.0;

QString text(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}
} // namespace

CanvasWidget::CanvasWidget(QSize canvas_, QRectF frame_, QWidget *parent)
	: QWidget(parent),
	  canvas(canvas_),
	  current(frame_)
{
	setMinimumSize(320, 180);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	setMouseTracking(true);
}

void CanvasWidget::setFrame(const QRectF &frame_)
{
	if (current == frame_)
		return;
	current = frame_;
	update();
	emit frameChanged(current);
}

QRectF CanvasWidget::area() const
{
	const double margin = HANDLE;
	const double scale = std::min((width() - 2 * margin) / canvas.width(), (height() - 2 * margin) / canvas.height());
	const QSizeF size(canvas.width() * scale, canvas.height() * scale);
	return {QPointF((width() - size.width()) / 2, (height() - size.height()) / 2), size};
}

QPointF CanvasWidget::toCanvas(const QPointF &pos) const
{
	const QRectF a = area();
	return {std::clamp((pos.x() - a.x()) * canvas.width() / a.width(), 0.0, (double)canvas.width()),
		std::clamp((pos.y() - a.y()) * canvas.height() / a.height(), 0.0, (double)canvas.height())};
}

QRectF CanvasWidget::toWidget(const QRectF &frame_) const
{
	const QRectF a = area();
	const double scale = a.width() / canvas.width();
	return {a.x() + frame_.x() * scale, a.y() + frame_.y() * scale, frame_.width() * scale,
		frame_.height() * scale};
}

int CanvasWidget::cornerAt(const QPointF &pos) const
{
	const QRectF r = toWidget(current);
	const QPointF corners[] = {r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft()};
	for (int i = 0; i < 4; i++) {
		const QPointF d = corners[i] - pos;
		if (std::abs(d.x()) <= HANDLE && std::abs(d.y()) <= HANDLE)
			return i;
	}
	return -1;
}

void CanvasWidget::updateCursor(const QPointF &pos)
{
	const int corner = cornerAt(pos);
	if (corner >= 0)
		setCursor(corner % 2 == 0 ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
	else if (toWidget(current).contains(pos))
		setCursor(Qt::SizeAllCursor);
	else
		setCursor(Qt::CrossCursor);
}

void CanvasWidget::mousePressEvent(QMouseEvent *event)
{
	if (event->button() != Qt::LeftButton)
		return;

	before = current;
	const int corner = cornerAt(event->position());
	if (corner >= 0) {
		// Die gegenüberliegende Ecke bleibt stehen.
		const QPointF opposite[] = {current.bottomRight(), current.bottomLeft(), current.topLeft(),
					    current.topRight()};
		anchor = opposite[corner];
		drag = Drag::Span;
	} else if (toWidget(current).contains(event->position())) {
		anchor = toCanvas(event->position()) - current.topLeft();
		drag = Drag::Move;
	} else {
		anchor = toCanvas(event->position());
		drag = Drag::Span;
	}
}

void CanvasWidget::mouseMoveEvent(QMouseEvent *event)
{
	if (drag == Drag::None) {
		updateCursor(event->position());
		return;
	}

	const QPointF pos = toCanvas(event->position());
	if (drag == Drag::Span) {
		setFrame(QRectF(anchor, pos).normalized());
	} else {
		QRectF moved = current;
		moved.moveTo(std::clamp(pos.x() - anchor.x(), 0.0, canvas.width() - current.width()),
			     std::clamp(pos.y() - anchor.y(), 0.0, canvas.height() - current.height()));
		setFrame(moved);
	}
}

void CanvasWidget::mouseReleaseEvent(QMouseEvent *event)
{
	if (event->button() != Qt::LeftButton || drag == Drag::None)
		return;

	// Ein bloßer Klick soll den Rahmen nicht auf null schrumpfen.
	if (current.width() < MIN_PIXELS || current.height() < MIN_PIXELS)
		setFrame(before);
	drag = Drag::None;
	updateCursor(event->position());
}

void CanvasWidget::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);

	const QRectF a = area();
	p.fillRect(a, QColor(20, 20, 24));

	p.setPen(QColor(60, 60, 68));
	for (int i = 1; i < 4; i++) {
		p.drawLine(QPointF(a.x() + a.width() * i / 4, a.top()), QPointF(a.x() + a.width() * i / 4, a.bottom()));
		p.drawLine(QPointF(a.left(), a.y() + a.height() * i / 4), QPointF(a.right(), a.y() + a.height() * i / 4));
	}
	p.setPen(QColor(120, 120, 130));
	p.drawRect(a);

	const QRectF r = toWidget(current);
	const QColor accent(70, 150, 255);
	p.fillRect(r, QColor(70, 150, 255, 70));
	p.setPen(QPen(accent, 2));
	p.drawRect(r);
	p.setPen(Qt::NoPen);
	p.setBrush(accent);
	for (const QPointF &c : {r.topLeft(), r.topRight(), r.bottomLeft(), r.bottomRight()})
		p.drawRect(QRectF(c.x() - 4, c.y() - 4, 8, 8));
}

PositionDialog::PositionDialog(QSize canvas_, const OverlayRect &rect, QWidget *parent)
	: QDialog(parent),
	  canvas(canvas_)
{
	setWindowTitle(text("Position.Title"));

	const QRectF frame(rect.x * canvas.width(), rect.y * canvas.height(), rect.w * canvas.width(),
			   rect.h * canvas.height());

	auto *hint = new QLabel(text("Position.Hint"), this);
	hint->setWordWrap(true);
	view = new CanvasWidget(canvas, frame, this);

	auto *fields = new QHBoxLayout;
	auto addField = [&](const char *key, int min, int max) {
		auto *box = new QSpinBox(this);
		box->setRange(min, max);
		box->setSuffix(" px");
		fields->addWidget(new QLabel(text(key), this));
		fields->addWidget(box);
		connect(box, &QSpinBox::valueChanged, this, [this, box](int value) {
			if (box == w)
				wanted.setWidth(value);
			else if (box == h)
				wanted.setHeight(value);
			readFields();
		});
		return box;
	};
	{
		// Beim Anlegen melden die Felder schon Änderungen.
		x = y = w = h = nullptr;
		x = addField("Position.X", 0, canvas.width() - (int)MIN_PIXELS);
		y = addField("Position.Y", 0, canvas.height() - (int)MIN_PIXELS);
		w = addField("Position.W", (int)MIN_PIXELS, canvas.width());
		h = addField("Position.H", (int)MIN_PIXELS, canvas.height());
	}
	fields->addStretch();

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	auto *full = buttons->addButton(text("Position.Full"), QDialogButtonBox::ActionRole);
	connect(full, &QPushButton::clicked, this, [this] { view->setFrame(QRectF(QPointF(0, 0), QSizeF(canvas))); });
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	connect(view, &CanvasWidget::frameChanged, this, &PositionDialog::showFrame);

	auto *layout = new QVBoxLayout(this);
	layout->addWidget(hint);
	layout->addWidget(view, 1);
	layout->addLayout(fields);
	layout->addWidget(buttons);

	showFrame(frame);
}

void PositionDialog::showFrame(const QRectF &frame)
{
	wanted = QSize(qRound(frame.width()), qRound(frame.height()));
	fillFields(frame);
}

void PositionDialog::fillFields(const QRectF &frame)
{
	const QSignalBlocker bx(x), by(y), bw(w), bh(h);
	x->setValue(qRound(frame.x()));
	y->setValue(qRound(frame.y()));
	w->setValue(qRound(frame.width()));
	h->setValue(qRound(frame.height()));
}

void PositionDialog::readFields()
{
	if (!x || !y || !w || !h)
		return;

	// Position hat Vorrang, die Größe wird auf den Rest der Fläche begrenzt.
	// Rückt der Rahmen zurück, bekommt er seine eingestellte Größe wieder.
	const int px = x->value();
	const int py = y->value();
	const QRectF frame(px, py, std::min(wanted.width(), canvas.width() - px),
			   std::min(wanted.height(), canvas.height() - py));
	const QSignalBlocker blocker(view);
	view->setFrame(frame);
	fillFields(frame);
}

OverlayRect PositionDialog::rect() const
{
	const QRectF f = view->frame();
	return {f.x() / canvas.width(), f.y() / canvas.height(), f.width() / canvas.width(),
		f.height() / canvas.height()};
}
