#include "overlay.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <QWebEngineView>
#include <QWheelEvent>

#include "log.h"

Overlay::Overlay(QObject* parent) : QObject(parent)
{
    profile_ = new QWebEngineProfile(this); // no name = private profile, nothing is stored on disk
    page_ = new QWebEnginePage(profile_, this);
    page_->setBackgroundColor(Qt::transparent);
    QWebEngineSettings* st = page_->settings();
    st->setAttribute(QWebEngineSettings::PlaybackRequiresUserGesture, false);
    st->setAttribute(QWebEngineSettings::JavascriptCanOpenWindows, false);
    st->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, true);

    view_ = new QWebEngineView();
    view_->setPage(page_);
    view_->setAttribute(Qt::WA_DontShowOnScreen, true); // rendered, never shown
    view_->setAttribute(Qt::WA_TranslucentBackground, true);
    view_->setStyleSheet(QStringLiteral("background: transparent"));
    view_->resize(kWidth, kHeight);
    view_->show();

    timer_.setInterval(33);
    connect(&timer_, &QTimer::timeout, this, &Overlay::Tick);
}

Overlay::~Overlay()
{
    timer_.stop();
    delete view_; // the view first, then the page, then the profile (Qt wants this order)
    delete page_;
    delete profile_;
}

QUrl Overlay::ParseSource(const QString& textIn)
{
    const QString text = textIn.trimmed();
    if (text.isEmpty()) return QUrl();
    if (text.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) || text.startsWith(QLatin1String("https://"), Qt::CaseInsensitive) ||
        text.startsWith(QLatin1String("file://"), Qt::CaseInsensitive))
        return QUrl(text);
    if (QFileInfo::exists(text)) return QUrl::fromLocalFile(QFileInfo(text).absoluteFilePath());
    if (text.contains(QLatin1Char('.')) && !text.contains(QLatin1Char(' ')) && !text.startsWith(QLatin1Char('/'))) return QUrl(QStringLiteral("https://") + text);
    return QUrl::fromLocalFile(text);
}

void Overlay::SetSource(const QString& text)
{
    if (source_ == text) return;
    source_ = text;
    Apply();
}

void Overlay::SetEnabled(bool on)
{
    if (enabled_ == on) return;
    enabled_ = on;
    Apply();
}

void Overlay::Reload()
{
    if (enabled_ && !source_.trimmed().isEmpty()) view_->reload();
}

void Overlay::Apply()
{
    const QUrl url = ParseSource(source_);
    if (enabled_ && url.isValid() && !url.isEmpty())
    {
        swlog::Write(QStringLiteral("overlay: loading ") + url.toString());
        view_->setUrl(url);
        timer_.start();
    }
    else
    {
        timer_.stop();
        view_->setUrl(QUrl(QStringLiteral("about:blank"))); // stops scripts and sound
        QMutexLocker l(&mutex_);
        latest_ = QImage();
    }
}

void Overlay::Tick()
{
    QImage img(kWidth, kHeight, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    view_->render(&img, QPoint(), QRegion(), QWidget::DrawChildren);
    QMutexLocker l(&mutex_);
    latest_ = img;
}

QImage Overlay::Latest() const
{
    QMutexLocker l(&mutex_);
    return latest_;
}

QObject* Overlay::Target() const { return view_->focusProxy() ? static_cast<QObject*>(view_->focusProxy()) : static_cast<QObject*>(view_); }

void Overlay::SendMouse(QEvent::Type type, const QPointF& pos, Qt::MouseButton button, Qt::MouseButtons buttons, Qt::KeyboardModifiers mods)
{
    QMouseEvent ev(type, pos, view_->mapToGlobal(pos.toPoint()), button, buttons, mods);
    QCoreApplication::sendEvent(Target(), &ev);
}

void Overlay::SendWheel(const QPointF& pos, const QPoint& angleDelta, Qt::KeyboardModifiers mods)
{
    QWheelEvent ev(pos, view_->mapToGlobal(pos.toPoint()), QPoint(), angleDelta, Qt::NoButton, mods, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(Target(), &ev);
}

void Overlay::SendKey(QEvent::Type type, int key, Qt::KeyboardModifiers mods, const QString& text)
{
    QKeyEvent ev(type, key, mods, text);
    view_->setFocus();
    QCoreApplication::sendEvent(Target(), &ev);
}

// ------------------------------------------------------------------------------------------ Interact window

InteractWindow::InteractWindow(Overlay* overlay, QWidget* parent) : QWidget(parent, Qt::Window), overlay_(overlay)
{
    setWindowTitle(QStringLiteral("SimpleWebcam: interact with the overlay"));
    setAttribute(Qt::WA_DeleteOnClose, false);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    resize(960, 540);
    timer_.setInterval(33);
    connect(&timer_, &QTimer::timeout, this, [this] { update(); });
    timer_.start();
}

QRectF InteractWindow::Picture() const
{
    const double s = qMin(width() / double(Overlay::kWidth), height() / double(Overlay::kHeight));
    const double w = Overlay::kWidth * s, h = Overlay::kHeight * s;
    return QRectF((width() - w) / 2, (height() - h) / 2, w, h);
}

QPointF InteractWindow::ToPage(const QPointF& p) const
{
    const QRectF r = Picture();
    return QPointF((p.x() - r.x()) * Overlay::kWidth / r.width(), (p.y() - r.y()) * Overlay::kHeight / r.height());
}

void InteractWindow::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(40, 44, 52));
    const QRectF r = Picture();
    // a light checkerboard shows which parts of the overlay are transparent
    p.setClipRect(r);
    for (int y = 0; y < int(r.height()) + 16; y += 16)
        for (int x = 0; x < int(r.width()) + 16; x += 16)
            p.fillRect(QRectF(r.x() + x, r.y() + y, 16, 16), ((x / 16 + y / 16) & 1) ? QColor(96, 100, 108) : QColor(78, 82, 90));
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QImage img = overlay_->Latest();
    if (!img.isNull()) p.drawImage(r, img);
    else
    {
        p.setPen(Qt::white);
        p.drawText(r, Qt::AlignCenter, tr("The overlay is off or has no address."));
    }
}

void InteractWindow::mousePressEvent(QMouseEvent* e)
{
    setFocus();
    overlay_->SendMouse(QEvent::MouseButtonPress, ToPage(e->position()), e->button(), e->buttons(), e->modifiers());
}

void InteractWindow::mouseReleaseEvent(QMouseEvent* e)
{
    overlay_->SendMouse(QEvent::MouseButtonRelease, ToPage(e->position()), e->button(), e->buttons(), e->modifiers());
}

void InteractWindow::mouseMoveEvent(QMouseEvent* e)
{
    overlay_->SendMouse(QEvent::MouseMove, ToPage(e->position()), Qt::NoButton, e->buttons(), e->modifiers());
}

void InteractWindow::wheelEvent(QWheelEvent* e) { overlay_->SendWheel(ToPage(e->position()), e->angleDelta(), e->modifiers()); }

void InteractWindow::keyPressEvent(QKeyEvent* e) { overlay_->SendKey(QEvent::KeyPress, e->key(), e->modifiers(), e->text()); }

void InteractWindow::keyReleaseEvent(QKeyEvent* e) { overlay_->SendKey(QEvent::KeyRelease, e->key(), e->modifiers(), e->text()); }

void InteractWindow::closeEvent(QCloseEvent* e)
{
    emit closed();
    e->accept();
}
