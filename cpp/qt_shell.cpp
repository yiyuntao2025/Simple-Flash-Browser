#include "chrome_bridge.h"

#include <algorithm>

#include <QtCore/QBuffer>
#include <QtCore/QDir>
#include <QtCore/QEvent>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QIODevice>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMap>
#include <QtCore/QPoint>
#include <QtCore/QSettings>
#include <QtCore/QStandardPaths>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>
#include <QtCore/QVariant>
#include <QtGui/QCloseEvent>
#include <QtGui/QColor>
#include <QtGui/QCursor>
#include <QtGui/QDesktopServices>
#include <QtGui/QFont>
#include <QtGui/QGuiApplication>
#include <QtGui/QIcon>
#include <QtGui/QKeySequence>
#include <QtGui/QLinearGradient>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPalette>
#include <QtGui/QPixmap>
#include <QtGui/QScreen>
#include <QtGui/QShowEvent>
#include <QtGui/QWindow>
#include <QtWidgets/QAction>
#include <QtWidgets/QActionGroup>
#include <QtWidgets/QApplication>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QMainWindow>
#include <QtWidgets/QMenu>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QToolTip>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>
#include <QtWebChannel/QWebChannel>
#include <QtWebEngineWidgets/QWebEngineCertificateError>
#include <QtWebEngineWidgets/QWebEngineDownloadItem>
#include <QtWebEngineWidgets/QWebEngineFullScreenRequest>
#include <QtWebEngineWidgets/QWebEngineHistory>
#include <QtWebEngineWidgets/QWebEnginePage>
#include <QtWebEngineWidgets/QWebEngineProfile>
#include <QtWebEngineWidgets/QWebEngineScript>
#include <QtWebEngineWidgets/QWebEngineScriptCollection>
#include <QtWebEngineWidgets/QWebEngineSettings>
#include <QtWebEngineWidgets/QWebEngineView>

#ifdef _WIN32
#include <windows.h>
#endif

extern "C" {
char* fb_build_search_url(const char* query, const char* engine);
void fb_free_string(char* ptr);
int fb_looks_like_url(const char* text);
int fb_is_windows_path(const char* text);
const char* fb_normalize_engine(const char* name);
const char* fb_engine_label(const char* name);
}

static const int kChromeHeight = 100;
static const int kFrameMargin = 6;

static QString g_base;
static QString g_token;
static QString g_ruffleScript;
static QString g_appRoot;
static bool g_flashAvailable = false;
static QString g_flashVersion;
static QString g_flashPath;
static QString g_flashSource;
static QString g_flashHint;

static const char* DARK_THEME = R"QSS(
QMenu {
    background: #141c29;
    border: 1px solid rgba(255, 255, 255, 0.12);
    border-radius: 10px;
    padding: 6px;
    color: #dbe6f7;
}
QMenu::item {
    padding: 6px 26px 6px 24px;
    border-radius: 6px;
}
QMenu::item:selected {
    background: rgba(255, 106, 61, 0.22);
    color: #ffffff;
}
QMenu::item:disabled {
    color: #64748b;
}
QMenu::separator {
    height: 1px;
    background: rgba(255, 255, 255, 0.08);
    margin: 5px 8px;
}
QToolTip {
    background: #141c29;
    color: #dbe6f7;
    border: 1px solid rgba(255, 255, 255, 0.14);
    padding: 5px 9px;
}
QMessageBox, QDialog {
    background: #111823;
    color: #dbe6f7;
}
QMessageBox QLabel {
    color: #dbe6f7;
}
QPushButton {
    background: #1d2839;
    color: #dbe6f7;
    border: 1px solid rgba(255, 255, 255, 0.12);
    border-radius: 8px;
    padding: 6px 18px;
}
QPushButton:hover {
    background: #26344a;
}
)QSS";

static const char* LIGHT_THEME = R"QSS(
QMenu {
    background: #ffffff;
    border: 1px solid rgba(15, 23, 42, 0.14);
    border-radius: 10px;
    padding: 6px;
    color: #1b2a44;
}
QMenu::item {
    padding: 6px 26px 6px 24px;
    border-radius: 6px;
}
QMenu::item:selected {
    background: rgba(255, 106, 61, 0.16);
    color: #0b1526;
}
QMenu::item:disabled {
    color: #98a6ba;
}
QMenu::separator {
    height: 1px;
    background: rgba(15, 23, 42, 0.1);
    margin: 5px 8px;
}
QToolTip {
    background: #ffffff;
    color: #1b2a44;
    border: 1px solid rgba(15, 23, 42, 0.16);
    padding: 5px 9px;
}
QMessageBox, QDialog {
    background: #f6f8fc;
    color: #1b2a44;
}
QMessageBox QLabel {
    color: #1b2a44;
}
QPushButton {
    background: #eef2f9;
    color: #1b2a44;
    border: 1px solid rgba(15, 23, 42, 0.14);
    border-radius: 8px;
    padding: 6px 18px;
}
QPushButton:hover {
    background: #e2e8f4;
}
)QSS";

static QString engine_label(const QString& name) {
    QByteArray encoded = name.toUtf8();
    return QString::fromUtf8(fb_engine_label(encoded.constData()));
}

static QString normalize_engine(const QString& name) {
    QByteArray encoded = name.toUtf8();
    return QString::fromUtf8(fb_normalize_engine(encoded.constData()));
}

static QString build_search_url(const QString& query, const QString& engine) {
    QByteArray query_bytes = query.toUtf8();
    QByteArray engine_bytes = engine.toUtf8();
    char* raw = fb_build_search_url(query_bytes.constData(), engine_bytes.constData());
    QString result = raw ? QString::fromUtf8(raw) : QString();
    if (raw) {
        fb_free_string(raw);
    }
    return result;
}

static bool looks_like_url(const QString& text) {
    QByteArray encoded = text.toUtf8();
    return fb_looks_like_url(encoded.constData()) != 0;
}

static bool is_windows_path(const QString& text) {
    QByteArray encoded = text.toUtf8();
    return fb_is_windows_path(encoded.constData()) != 0;
}

static void apply_theme(QApplication* app, bool dark) {
    if (app) {
        app->setStyleSheet(dark ? DARK_THEME : LIGHT_THEME);
    }
}

static QIcon build_app_icon() {
    const int size = 64;
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    QLinearGradient gradient(0, 0, size, size);
    gradient.setColorAt(0.0, QColor("#ff8a3d"));
    gradient.setColorAt(1.0, QColor("#ff2d6f"));
    painter.setPen(Qt::NoPen);
    painter.setBrush(gradient);
    painter.drawRoundedRect(2, 2, size - 4, size - 4, 17, 17);
    QFont font("Segoe UI", 32, QFont::Black);
    painter.setFont(font);
    painter.setPen(QColor("#ffffff"));
    painter.drawText(QRect(0, -1, size, size), Qt::AlignCenter, "F");
    painter.end();
    return QIcon(pixmap);
}

static QString icon_to_data_url(const QIcon& icon) {
    if (icon.isNull()) {
        return "";
    }
    QPixmap pixmap = icon.pixmap(32, 32);
    if (pixmap.isNull()) {
        return "";
    }
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    pixmap.save(&buffer, "PNG");
    buffer.close();
    return "data:image/png;base64," + QString::fromLatin1(data.toBase64());
}

static void style_native_window(WId id, bool dark) {
#ifdef _WIN32
    typedef HRESULT(WINAPI * DwmSetWindowAttributeFn)(HWND, DWORD, LPCVOID, DWORD);
    static HMODULE module = LoadLibraryW(L"dwmapi.dll");
    if (!module) {
        return;
    }
    static auto fn = (DwmSetWindowAttributeFn)GetProcAddress(module, "DwmSetWindowAttribute");
    if (!fn) {
        return;
    }
    int value = dark ? 1 : 0;
    HWND hwnd = reinterpret_cast<HWND>(id);
    fn(hwnd, 20, &value, sizeof(value));
    fn(hwnd, 19, &value, sizeof(value));
    int corner = 2;
    fn(hwnd, 33, &corner, sizeof(corner));
#else
    Q_UNUSED(id);
    Q_UNUSED(dark);
#endif
}

class Frame : public QWidget {
 public:
  Frame(QWidget* window, int margin, const QString& background)
      : QWidget(window), window_(window), margin_(margin), background_(QColor(background)) {
    setMouseTracking(true);
  }

  void set_background(const QString& color) {
    background_ = QColor(color);
    update();
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.fillRect(rect(), background_);
  }

  Qt::Edges edges(const QPoint& pos) const {
    QRect area = rect();
    Qt::Edges result;
    if (pos.x() <= margin_) {
      result |= Qt::LeftEdge;
    } else if (pos.x() >= area.width() - margin_) {
      result |= Qt::RightEdge;
    }
    if (pos.y() <= margin_) {
      result |= Qt::TopEdge;
    } else if (pos.y() >= area.height() - margin_) {
      result |= Qt::BottomEdge;
    }
    return result;
  }

  Qt::CursorShape cursor_for(Qt::Edges value) const {
    struct Entry {
      Qt::Edges edges;
      Qt::CursorShape cursor;
    };
    const Entry corners[] = {
        {Qt::LeftEdge | Qt::TopEdge, Qt::SizeFDiagCursor},
        {Qt::RightEdge | Qt::BottomEdge, Qt::SizeFDiagCursor},
        {Qt::RightEdge | Qt::TopEdge, Qt::SizeBDiagCursor},
        {Qt::LeftEdge | Qt::BottomEdge, Qt::SizeBDiagCursor},
    };
    for (const auto& entry : corners) {
      if (value == entry.edges) {
        return entry.cursor;
      }
    }
    if (value & (Qt::LeftEdge | Qt::RightEdge)) {
      return Qt::SizeHorCursor;
    }
    if (value & (Qt::TopEdge | Qt::BottomEdge)) {
      return Qt::SizeVerCursor;
    }
    return Qt::ArrowCursor;
  }

  void mouseMoveEvent(QMouseEvent* event) override {
    if (window_->isMaximized()) {
      unsetCursor();
    } else {
      setCursor(cursor_for(edges(event->pos())));
    }
    QWidget::mouseMoveEvent(event);
  }

  void leaveEvent(QEvent* event) override {
    unsetCursor();
    QWidget::leaveEvent(event);
  }

  void mousePressEvent(QMouseEvent* event) override {
    Qt::Edges current = edges(event->pos());
    if (event->button() == Qt::LeftButton && current && !window_->isMaximized()) {
      if (QWindow* handle = window_->windowHandle()) {
        handle->startSystemResize(current);
      }
      event->accept();
      return;
    }
    QWidget::mousePressEvent(event);
  }

 private:
  QWidget* window_;
  int margin_;
  QColor background_;
};

class ChromePage : public QWebEnginePage {
 public:
  ChromePage(QWebEngineProfile* profile, QObject* parent, const QString& base)
      : QWebEnginePage(profile, parent), base_(base) {}

 protected:
  bool acceptNavigationRequest(const QUrl& url, NavigationType type, bool isMainFrame) override {
    if (isMainFrame && !url.toString().startsWith(base_)) {
      return false;
    }
    return QWebEnginePage::acceptNavigationRequest(url, type, isMainFrame);
  }

  void javaScriptConsoleMessage(JavaScriptConsoleMessageLevel, const QString&, int, const QString&) override {}

 private:
  QString base_;
};

class MainWindow;

class BrowserPage : public QWebEnginePage {
 public:
  BrowserPage(QWebEngineProfile* profile, MainWindow* owner, bool flash_available);
  void set_view(QWebEngineView* view) { view_ = view; }

 protected:
  bool acceptNavigationRequest(const QUrl& url, NavigationType type, bool isMainFrame) override;
  QWebEnginePage* createWindow(WebWindowType type) override;
  bool certificateError(const QWebEngineCertificateError& error) override;
  void javaScriptConsoleMessage(JavaScriptConsoleMessageLevel, const QString&, int, const QString&) override {}

 private:
  MainWindow* owner_;
  bool flashAvailable_;
  QWebEngineView* view_;
};

class MainWindow : public QMainWindow {
  friend class ChromeBridge;

 public:
  MainWindow() {
    useRuffle_ = !g_flashAvailable;
    stateTimer_ = new QTimer(this);
    stateTimer_->setSingleShot(true);
    connect(stateTimer_, &QTimer::timeout, this, [this]() { emit_state(); });

    settings_ = new QSettings("FlashBrowser", "FlashBrowser", this);
    QString theme_mode = settings_->value("theme", "system").toString();
    themeMode_ = (theme_mode == "light" || theme_mode == "dark" || theme_mode == "system")
                     ? theme_mode
                     : QString("system");
    searchEngine_ = normalize_engine(
        settings_->value("searchEngine", QString("bing")).toString());
    themeDark_ = effective_dark();
    apply_theme(qApp, themeDark_);
    connect(qApp, &QGuiApplication::paletteChanged, this,
            [this](const QPalette&) { on_palette_changed(); });

    setWindowTitle("Flash Browser");
    setWindowIcon(build_app_icon());
    setWindowFlags(Qt::FramelessWindowHint | Qt::WindowSystemMenuHint |
                   Qt::WindowMinMaxButtonsHint);
    setMinimumSize(780, 520);
    resize_to_screen();

    setup_profile();
    setup_actions();
    setup_ui();
    add_tab(home_url());
  }

  void new_tab() { add_tab(home_url()); }

  QWebEngineView* add_tab(const QUrl& url = QUrl(), bool background = false) {
    QWebEngineView* view = new QWebEngineView();
    BrowserPage* page = new BrowserPage(profile_, this, g_flashAvailable);
    page->set_view(view);
    view->setPage(page);
    page->setParent(view);
    view->setProperty("_icon_data", QString(""));
    view->setProperty("_loading", false);
    apply_settings(view);

    int index = stack_->addWidget(view);
    if (!background) {
      stack_->setCurrentIndex(index);
    }

    connect(view, &QWebEngineView::titleChanged, this,
            [this, view](const QString& title) { on_title(view, title); });
    connect(view, &QWebEngineView::iconChanged, this,
            [this, view](const QIcon& icon) { on_icon(view, icon); });
    connect(view, &QWebEngineView::urlChanged, this,
            [this, view](const QUrl& changed) { on_view_url(view, changed); });
    connect(view, &QWebEngineView::loadStarted, this,
            [this, view]() { on_load_started(view); });
    connect(view, &QWebEngineView::loadFinished, this,
            [this, view](bool ok) { on_load_finished(view, ok); });
    connect(page, &QWebEnginePage::fullScreenRequested, this,
            [this](QWebEngineFullScreenRequest request) { on_fullscreen_request(request); });

    if (url.isValid()) {
      view->setUrl(url);
    }
    push_state();
    return view;
  }

  QWebEngineView* current_view() {
    return qobject_cast<QWebEngineView*>(stack_->currentWidget());
  }

  QWebEngineView* view_for_page(QWebEnginePage* page) {
    for (int index = 0; index < stack_->count(); ++index) {
      QWebEngineView* view = qobject_cast<QWebEngineView*>(stack_->widget(index));
      if (view && view->page() == page) {
        return view;
      }
    }
    return nullptr;
  }

  void select_tab(int index) {
    if (index >= 0 && index < stack_->count()) {
      stack_->setCurrentIndex(index);
    }
  }

  void navigate(const QString& text) {
    QString value = text.trimmed();
    if (value.isEmpty()) {
      return;
    }
    QWebEngineView* view = current_view();
    if (!view) {
      view = add_tab();
    }
    if (value.toLower().startsWith("flashbrowser://")) {
      view->setUrl(QUrl(home_url()));
      return;
    }
    if (is_windows_path(value)) {
      view->setUrl(QUrl::fromLocalFile(value));
      return;
    }
    if (looks_like_url(value)) {
      view->setUrl(QUrl::fromUserInput(value));
      return;
    }
    view->setUrl(QUrl(build_search_url(value, searchEngine_)));
  }

  void go_back() {
    if (QWebEngineView* view = current_view()) {
      view->back();
    }
  }

  void go_forward() {
    if (QWebEngineView* view = current_view()) {
      view->forward();
    }
  }

  void reload() {
    if (QWebEngineView* view = current_view()) {
      view->reload();
    }
  }

  void stop() {
    if (QWebEngineView* view = current_view()) {
      view->stop();
    }
  }

  void go_home() {
    QWebEngineView* view = current_view();
    if (!view) {
      return;
    }
    useRuffle_ = actRuffle_->isChecked();
    view->setUrl(QUrl(home_url()));
  }

  void focus_address() {
    if (chrome_page_) {
      chrome_page_->runJavaScript("window.__focusAddress && window.__focusAddress();");
    }
  }

  void open_file() {
    QString start_dir = QDir::homePath();
    QString path = QFileDialog::getOpenFileName(
        this, "打开 Flash 或网页文件", start_dir,
        "Flash 影片 (*.swf);;网页 (*.html *.htm *.xhtml);;所有文件 (*.*)");
    if (path.isEmpty()) {
      return;
    }
    QWebEngineView* view = current_view();
    if (!view) {
      view = add_tab();
    }
    view->setUrl(QUrl::fromLocalFile(path));
  }

  void open_swf(const QUrl& url, QWebEnginePage* page) {
    QWebEngineView* view = page ? view_for_page(page) : nullptr;
    if (!view) {
      view = current_view();
    }
    if (!view) {
      return;
    }
    QString src;
    QString name;
    if (url.isLocalFile()) {
      QString local_path = url.toLocalFile();
      src = proxy_url_for_file(local_path);
      name = QFileInfo(local_path).fileName();
    } else {
      src = proxy_url_for_remote(url.toString());
      name = QFileInfo(url.path()).fileName();
      if (name.isEmpty()) {
        name = "flash.swf";
      }
    }
    view->setUrl(QUrl(viewer_url(src, name, theme_value())));
  }

  void toggle_ruffle(bool enabled) {
    useRuffle_ = enabled;
    if (useRuffle_) {
      install_ruffle();
    } else {
      uninstall_ruffle();
    }
    push_state();
    QWebEngineView* view = current_view();
    if (view) {
      if (view->url().toString().startsWith(g_base + "/home")) {
        view->setUrl(QUrl(home_url()));
      } else {
        view->reload();
      }
    }
  }

  void open_flash_dir() {
    QString folder = QDir(g_appRoot).filePath("pepperflash");
    QDir().mkpath(folder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
  }

  void show_app_menu() {
    if (!appMenu_) {
      appMenu_ = new QMenu(this);
      appMenu_->addAction(actNewTab_);
      appMenu_->addAction(actOpen_);
      appMenu_->addSeparator();

      QMenu* engines_menu = appMenu_->addMenu("搜索引擎");
      for (const QString& key : {QString("bing"), QString("baidu"), QString("google")}) {
        engines_menu->addAction(engineActions_.value(key));
      }

      QMenu* appearance_menu = appMenu_->addMenu("外观");
      for (const QString& mode : {QString("system"), QString("light"), QString("dark")}) {
        appearance_menu->addAction(themeActions_.value(mode));
      }

      appMenu_->addSeparator();
      appMenu_->addAction(actRuffle_);
      appMenu_->addAction(actFlashDir_);
      appMenu_->addSeparator();
      appMenu_->addAction(actAbout_);
      appMenu_->addAction(actQuit_);
    }
    appMenu_->popup(QCursor::pos());
  }

  void start_drag() {
    if (isMaximized()) {
      return;
    }
    if (QWindow* handle = windowHandle()) {
      handle->startSystemMove();
    }
  }

  void toggle_maximize() {
    if (isMaximized()) {
      showNormal();
    } else {
      showMaximized();
    }
  }

  void close_tab(int index) {
    if (index < 0 || index >= stack_->count()) {
      return;
    }
    QWebEngineView* view = qobject_cast<QWebEngineView*>(stack_->widget(index));
    if (stack_->count() <= 1) {
      stop_view(view);
      close();
      return;
    }
    stop_view(view);
    stack_->removeWidget(view);
    if (view) {
      QWebEnginePage* page = view->page();
      view->deleteLater();
      if (page) {
        page->deleteLater();
      }
    }
    push_state();
  }

  void emit_state() {
    QWebEngineView* view = current_view();
    QJsonArray tabs;
    for (int index = 0; index < stack_->count(); ++index) {
      QWebEngineView* item = qobject_cast<QWebEngineView*>(stack_->widget(index));
      if (!item) {
        continue;
      }
      QJsonObject tab;
      QString title = item->title();
      tab["title"] = title.isEmpty() ? QString("新标签页") : title;
      tab["icon"] = item->property("_icon_data").toString();
      tab["loading"] = item->property("_loading").toBool();
      tabs.append(tab);
    }

    QString status_class;
    QString status_text;
    QString status_title;
    if (g_flashAvailable) {
      status_class = "ok";
      status_text = QString("Flash %1").arg(g_flashVersion);
      status_title = QString("原生 Flash %1\n%2").arg(g_flashVersion, g_flashPath);
      if (useRuffle_) {
        status_text += " · Ruffle";
        status_title += "\nRuffle 模拟已启用";
      }
    } else if (useRuffle_) {
      status_class = "warn";
      status_text = "Ruffle 模拟";
      status_title = "已启用内置 Ruffle 开源 Flash 模拟器";
    } else {
      status_class = "off";
      status_text = "无 Flash";
      status_title = "未检测到 Flash，Ruffle 已关闭";
    }

    QString display_url = view ? view->url().toString() : QString();
    if (display_url.startsWith(g_base + "/home")) {
      display_url = "flashbrowser://home";
    }

    QJsonObject state;
    state["tabs"] = tabs;
    state["active"] = stack_->currentIndex();
    state["url"] = display_url;
    state["canBack"] = view ? view->history()->canGoBack() : false;
    state["canForward"] = view ? view->history()->canGoForward() : false;
    state["loading"] = view ? view->property("_loading").toBool() : false;
    state["maximized"] = isMaximized();
    state["statusClass"] = status_class;
    state["statusText"] = status_text;
    state["statusTitle"] = status_title;
    state["ruffle"] = useRuffle_;
    state["theme"] = theme_value();
    state["themeMode"] = themeMode_;
    state["searchEngine"] = searchEngine_;
    state["searchLabel"] = engine_label(searchEngine_);

    QString payload =
        QString::fromUtf8(QJsonDocument(state).toJson(QJsonDocument::Compact));
    if (bridge_) {
      bridge_->sendState(payload);
    }
  }

 protected:
  void showEvent(QShowEvent* event) override {
    QMainWindow::showEvent(event);
    if (!nativeStyleApplied_) {
      nativeStyleApplied_ = true;
      QTimer::singleShot(0, this, [this]() { style_native_window(winId(), themeDark_); });
    } else {
      style_native_window(winId(), themeDark_);
    }
  }

  void changeEvent(QEvent* event) override {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange) {
      push_state();
    } else if (event->type() == QEvent::WindowActivate) {
      sync_system_theme();
    }
  }

  void closeEvent(QCloseEvent* event) override {
    for (int index = 0; index < stack_->count(); ++index) {
      stop_view(qobject_cast<QWebEngineView*>(stack_->widget(index)));
    }
    QMainWindow::closeEvent(event);
  }

 private:
  bool system_is_dark() const {
#ifdef _WIN32
    QSettings reg("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                  QSettings::NativeFormat);
    QVariant value = reg.value("AppsUseLightTheme");
    if (value.isValid()) {
      return value.toInt() == 0;
    }
#endif
    return QApplication::palette().color(QPalette::Window).lightness() < 128;
  }

  bool effective_dark() const {
    if (themeMode_ == "dark") {
      return true;
    }
    if (themeMode_ == "light") {
      return false;
    }
    return system_is_dark();
  }

  QString theme_value() const { return themeDark_ ? "dark" : "light"; }

  QString frame_color() const { return themeDark_ ? "#070b11" : "#e3e9f4"; }

  QString chrome_background() const { return themeDark_ ? "#0b111a" : "#eef2f9"; }

  void toggle_theme() { set_theme_mode(themeDark_ ? "light" : "dark"); }

  void set_theme_mode(const QString& mode) {
    QString value = mode;
    if (value != "system" && value != "light" && value != "dark") {
      value = "system";
    }
    themeMode_ = value;
    settings_->setValue("theme", value);
    apply_theme_visuals();
  }

  void apply_theme_visuals() {
    themeDark_ = effective_dark();
    apply_theme(qApp, themeDark_);
    if (frame_) {
      frame_->set_background(frame_color());
    }
    if (chrome_page_) {
      chrome_page_->setBackgroundColor(QColor(chrome_background()));
    }
    if (nativeStyleApplied_) {
      style_native_window(winId(), themeDark_);
    }
    update_theme_actions();
    if (stack_) {
      for (int index = 0; index < stack_->count(); ++index) {
        apply_local_preferences(qobject_cast<QWebEngineView*>(stack_->widget(index)));
      }
    }
    push_state();
  }

  void on_palette_changed() {
    if (themeMode_ == "system") {
      QTimer::singleShot(0, this, [this]() { sync_system_theme(); });
    }
  }

  void sync_system_theme() {
    if (themeMode_ != "system") {
      return;
    }
    if (system_is_dark() != themeDark_) {
      apply_theme_visuals();
    }
  }

  void update_theme_actions() {
    for (auto it = themeActions_.begin(); it != themeActions_.end(); ++it) {
      it.value()->blockSignals(true);
      it.value()->setChecked(it.key() == themeMode_);
      it.value()->blockSignals(false);
    }
  }

  void set_search_engine(const QString& key) {
    QString normalized = normalize_engine(key);
    if (normalized == searchEngine_) {
      return;
    }
    searchEngine_ = normalized;
    settings_->setValue("searchEngine", normalized);
    update_engine_actions();
    if (stack_) {
      for (int index = 0; index < stack_->count(); ++index) {
        apply_local_preferences(qobject_cast<QWebEngineView*>(stack_->widget(index)));
      }
    }
    push_state();
  }

  void update_engine_actions() {
    for (auto it = engineActions_.begin(); it != engineActions_.end(); ++it) {
      it.value()->blockSignals(true);
      it.value()->setChecked(it.key() == searchEngine_);
      it.value()->blockSignals(false);
    }
  }

  void apply_local_preferences(QWebEngineView* view) {
    if (!view) {
      return;
    }
    if (!view->url().toString().startsWith(g_base)) {
      return;
    }
    QString theme = QString("\"%1\"").arg(theme_value());
    QString engine = QString("\"%1\"").arg(searchEngine_);
    QString script =
        QString("if (window.__setTheme) { window.__setTheme(%1); }"
                "if (window.__setEngine) { window.__setEngine(%2); }")
            .arg(theme, engine);
    view->page()->runJavaScript(script);
  }

  void setup_profile() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QString profile_dir = QDir(base).filePath("profile");
    QString cache_dir = QDir(base).filePath("cache");
    QDir().mkpath(profile_dir);
    QDir().mkpath(cache_dir);

    profile_ = new QWebEngineProfile("flashbrowser", this);
    profile_->setPersistentStoragePath(profile_dir);
    profile_->setCachePath(cache_dir);
    profile_->setPersistentCookiesPolicy(QWebEngineProfile::ForcePersistentCookies);
    profile_->setHttpCacheType(QWebEngineProfile::DiskHttpCache);
    connect(profile_, &QWebEngineProfile::downloadRequested, this,
            [this](QWebEngineDownloadItem* item) { on_download(item); });
    if (useRuffle_) {
      install_ruffle();
    }
  }

  void install_ruffle() {
    if (ruffleInstalled_) {
      return;
    }
    QWebEngineScript script;
    script.setName("flashassist-ruffle");
    script.setSourceCode(g_ruffleScript);
    script.setInjectionPoint(QWebEngineScript::DocumentCreation);
    script.setWorldId(QWebEngineScript::MainWorld);
    script.setRunsOnSubFrames(true);
    profile_->scripts()->insert(script);
    ruffleScript_ = script;
    ruffleInstalled_ = true;
  }

  void uninstall_ruffle() {
    if (!ruffleInstalled_) {
      return;
    }
    profile_->scripts()->remove(ruffleScript_);
    ruffleInstalled_ = false;
  }

  void setup_actions() {
    actBack_ = new QAction("后退", this);
    actBack_->setShortcut(QKeySequence("Alt+Left"));
    connect(actBack_, &QAction::triggered, this, [this]() { go_back(); });

    actForward_ = new QAction("前进", this);
    actForward_->setShortcut(QKeySequence("Alt+Right"));
    connect(actForward_, &QAction::triggered, this, [this]() { go_forward(); });

    actReload_ = new QAction("重新加载", this);
    actReload_->setShortcuts({QKeySequence("F5"), QKeySequence("Ctrl+R")});
    connect(actReload_, &QAction::triggered, this, [this]() { reload(); });

    actHome_ = new QAction("主页", this);
    actHome_->setShortcut(QKeySequence("Alt+Home"));
    connect(actHome_, &QAction::triggered, this, [this]() { go_home(); });

    actNewTab_ = new QAction("新建标签页", this);
    actNewTab_->setShortcut(QKeySequence("Ctrl+T"));
    connect(actNewTab_, &QAction::triggered, this, [this]() { new_tab(); });

    actOpen_ = new QAction("打开文件", this);
    actOpen_->setShortcut(QKeySequence("Ctrl+O"));
    connect(actOpen_, &QAction::triggered, this, [this]() { open_file(); });

    actCloseTab_ = new QAction("关闭标签页", this);
    actCloseTab_->setShortcut(QKeySequence("Ctrl+W"));
    connect(actCloseTab_, &QAction::triggered, this,
            [this]() { close_tab(stack_ ? stack_->currentIndex() : 0); });

    actQuit_ = new QAction("退出", this);
    actQuit_->setShortcut(QKeySequence("Ctrl+Q"));
    connect(actQuit_, &QAction::triggered, this, [this]() { close(); });

    actRuffle_ = new QAction("使用 Ruffle 模拟 Flash", this);
    actRuffle_->setCheckable(true);
    actRuffle_->blockSignals(true);
    actRuffle_->setChecked(useRuffle_);
    actRuffle_->blockSignals(false);
    connect(actRuffle_, &QAction::toggled, this,
            [this](bool checked) { toggle_ruffle(checked); });

    actFlashDir_ = new QAction("打开 pepperflash 目录", this);
    connect(actFlashDir_, &QAction::triggered, this, [this]() { open_flash_dir(); });

    actAbout_ = new QAction("关于 Flash Browser", this);
    connect(actAbout_, &QAction::triggered, this, [this]() { about(); });

    actFocus_ = new QAction("定位地址栏", this);
    actFocus_->setShortcut(QKeySequence("Ctrl+L"));
    connect(actFocus_, &QAction::triggered, this, [this]() { focus_address(); });
    addAction(actFocus_);

    engineGroup_ = new QActionGroup(this);
    engineGroup_->setExclusive(true);
    for (const QString& key : {QString("bing"), QString("baidu"), QString("google")}) {
      QAction* action = new QAction(engine_label(key), this);
      action->setCheckable(true);
      action->setChecked(key == searchEngine_);
      connect(action, &QAction::triggered, this,
              [this, key](bool checked) {
                if (checked) {
                  set_search_engine(key);
                }
              });
      engineGroup_->addAction(action);
      engineActions_.insert(key, action);
    }

    themeGroup_ = new QActionGroup(this);
    themeGroup_->setExclusive(true);
    QMap<QString, QString> theme_labels = {
        {"system", "跟随系统"}, {"light", "浅色"}, {"dark", "深色"}};
    for (const QString& mode : {QString("system"), QString("light"), QString("dark")}) {
      QAction* action = new QAction(theme_labels.value(mode), this);
      action->setCheckable(true);
      action->setChecked(mode == themeMode_);
      connect(action, &QAction::triggered, this,
              [this, mode](bool checked) {
                if (checked) {
                  set_theme_mode(mode);
                }
              });
      themeGroup_->addAction(action);
      themeActions_.insert(mode, action);
    }
  }

  void setup_ui() {
    frame_ = new Frame(this, kFrameMargin, frame_color());
    QVBoxLayout* layout = new QVBoxLayout(frame_);
    layout->setContentsMargins(kFrameMargin, kFrameMargin, kFrameMargin, kFrameMargin);
    layout->setSpacing(0);

    chrome_view_ = new QWebEngineView(frame_);
    chrome_view_->setFixedHeight(kChromeHeight);
    chrome_view_->setContextMenuPolicy(Qt::NoContextMenu);
    chrome_page_ = new ChromePage(profile_, this, g_base);
    chrome_page_->setBackgroundColor(QColor(chrome_background()));
    chrome_view_->setPage(chrome_page_);
    connect(chrome_view_, &QWebEngineView::loadFinished, this,
            [this](bool ok) { on_chrome_loaded(ok); });

    channel_ = new QWebChannel(chrome_page_);
    bridge_ = new ChromeBridge(this);
    channel_->registerObject("bridge", bridge_);
    chrome_page_->setWebChannel(channel_);

    stack_ = new QStackedWidget(frame_);
    connect(stack_, &QStackedWidget::currentChanged, this,
            [this](int index) { on_current_changed(index); });

    layout->addWidget(chrome_view_);
    layout->addWidget(stack_, 1);
    setCentralWidget(frame_);

    chrome_view_->setUrl(QUrl(g_base + "/chrome?theme=" + theme_value()));
  }

  void on_chrome_loaded(bool ok) {
    if (ok) {
      QTimer::singleShot(60, this, [this]() { focus_address(); });
    }
  }

  QString home_url() const {
    QUrlQuery query;
    query.addQueryItem("flash", g_flashAvailable ? "1" : "0");
    query.addQueryItem("version", g_flashVersion);
    query.addQueryItem("path", g_flashPath);
    query.addQueryItem("source", g_flashSource);
    query.addQueryItem("hint", g_flashHint);
    query.addQueryItem("ruffle", useRuffle_ ? "1" : "0");
    query.addQueryItem("theme", theme_value());
    query.addQueryItem("engine", searchEngine_);
    query.addQueryItem("engineLabel", engine_label(searchEngine_));
    return g_base + "/home?" + query.toString(QUrl::FullyEncoded);
  }

  QString viewer_url(const QString& src, const QString& name, const QString& theme) const {
    QUrlQuery query;
    query.addQueryItem("src", src);
    query.addQueryItem("name", name);
    query.addQueryItem("theme", theme);
    return g_base + "/viewer?" + query.toString(QUrl::FullyEncoded);
  }

  QString proxy_url_for_remote(const QString& url) const {
    QUrlQuery query;
    query.addQueryItem("t", g_token);
    query.addQueryItem("url", url);
    return g_base + "/proxy?" + query.toString(QUrl::FullyEncoded);
  }

  QString proxy_url_for_file(const QString& path) const {
    QUrlQuery query;
    query.addQueryItem("t", g_token);
    query.addQueryItem("file", path);
    return g_base + "/proxy?" + query.toString(QUrl::FullyEncoded);
  }

  void apply_settings(QWebEngineView* view) {
    QWebEngineSettings* settings = view->settings();
    settings->setAttribute(QWebEngineSettings::PluginsEnabled, true);
    settings->setAttribute(QWebEngineSettings::JavascriptEnabled, true);
    settings->setAttribute(QWebEngineSettings::FullScreenSupportEnabled, true);
    settings->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, true);
    settings->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, true);
    settings->setAttribute(QWebEngineSettings::AllowRunningInsecureContent, true);
  }

  void on_title(QWebEngineView* view, const QString& title) {
    if (view == current_view()) {
      setWindowTitle((title.isEmpty() ? QString("新标签页") : title) + " — Flash Browser");
    }
    push_state();
  }

  void on_icon(QWebEngineView* view, const QIcon& icon) {
    view->setProperty("_icon_data", icon_to_data_url(icon));
    push_state();
  }

  void on_view_url(QWebEngineView* view, const QUrl&) {
    if (view == current_view()) {
      push_state();
    }
  }

  void on_current_changed(int) {
    QWebEngineView* view = current_view();
    if (!view) {
      actBack_->setEnabled(false);
      actForward_->setEnabled(false);
    } else {
      update_nav_actions(view);
      QString title = view->title().isEmpty() ? QString("新标签页") : view->title();
      setWindowTitle(title + " — Flash Browser");
    }
    push_state();
  }

  void update_nav_actions(QWebEngineView* view) {
    QWebEngineHistory* history = view->history();
    actBack_->setEnabled(history->canGoBack());
    actForward_->setEnabled(history->canGoForward());
  }

  void on_load_started(QWebEngineView* view) {
    view->setProperty("_loading", true);
    push_state();
  }

  void on_load_finished(QWebEngineView* view, bool) {
    view->setProperty("_loading", false);
    if (view == current_view()) {
      update_nav_actions(view);
    }
    apply_local_preferences(view);
    push_state();
  }

  void push_state() {
    if (!stateTimer_->isActive()) {
      stateTimer_->start(0);
    }
  }

  void on_fullscreen_request(QWebEngineFullScreenRequest request) {
    request.accept();
    if (request.toggleOn()) {
      fullscreen_ = true;
      chrome_view_->hide();
      frame_->layout()->setContentsMargins(0, 0, 0, 0);
      showFullScreen();
    } else {
      exit_fullscreen();
    }
  }

  void exit_fullscreen() {
    if (!fullscreen_) {
      return;
    }
    fullscreen_ = false;
    frame_->layout()->setContentsMargins(kFrameMargin, kFrameMargin, kFrameMargin, kFrameMargin);
    chrome_view_->show();
    showNormal();
    push_state();
  }

  void on_download(QWebEngineDownloadItem* item) {
    QString downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    QString base_dir = downloads.isEmpty() ? QDir(QDir::homePath() + "/Downloads").absolutePath()
                                           : downloads;
    QString suggested = item->suggestedFileName();
    if (suggested.isEmpty()) {
      suggested = "download.bin";
    }
    QString path = QFileDialog::getSaveFileName(this, "保存文件", QDir(base_dir).filePath(suggested));
    if (path.isEmpty()) {
      item->cancel();
      return;
    }
    item->setPath(path);
    item->accept();
    connect(item, &QWebEngineDownloadItem::finished, this,
            [this]() { notify("下载完成"); });
  }

  void notify(const QString& text) { QToolTip::showText(QCursor::pos(), text, this); }

  void stop_view(QWebEngineView* view) {
    if (!view) {
      return;
    }
    if (QWebEnginePage* page = view->page()) {
      page->setAudioMuted(true);
      page->triggerAction(QWebEnginePage::Stop);
    }
    view->stop();
  }

  void about() {
    QMessageBox::about(
        this, "关于 Flash Browser",
        "<h3 style='margin:0 0 8px'>Flash Browser</h3>"
        "<p style='color:#9fb0c8;line-height:1.7'>基于 Qt WebEngine 5.15.2"
        "（Chromium 83，原生支持 Pepper Flash 的 Chromium 分支）。</p>"
        "<p style='color:#9fb0c8;line-height:1.7'>原生 Flash 需要 64 位 "
        "pepflashplayer.dll；未检测到时自动使用 Ruffle 开源模拟器。</p>");
  }

  void resize_to_screen() {
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
      resize(1280, 840);
      return;
    }
    QRect rect = screen->availableGeometry();
    int width = std::min(1320, std::max(780, rect.width() - 160));
    int height = std::min(880, std::max(520, rect.height() - 140));
    resize(width, height);
    move(rect.center().x() - width / 2, rect.center().y() - height / 2);
  }

  void apply_theme_defaults() {}

  bool useRuffle_ = true;
  bool ruffleInstalled_ = false;
  bool nativeStyleApplied_ = false;
  bool fullscreen_ = false;
  QTimer* stateTimer_ = nullptr;
  QSettings* settings_ = nullptr;
  QString themeMode_ = "system";
  QString searchEngine_ = "bing";
  bool themeDark_ = true;
  QWebEngineScript ruffleScript_;
  QWebEngineProfile* profile_ = nullptr;
  Frame* frame_ = nullptr;
  QWebEngineView* chrome_view_ = nullptr;
  ChromePage* chrome_page_ = nullptr;
  QWebChannel* channel_ = nullptr;
  ChromeBridge* bridge_ = nullptr;
  QStackedWidget* stack_ = nullptr;
  QMenu* appMenu_ = nullptr;

  QAction* actBack_ = nullptr;
  QAction* actForward_ = nullptr;
  QAction* actReload_ = nullptr;
  QAction* actHome_ = nullptr;
  QAction* actNewTab_ = nullptr;
  QAction* actOpen_ = nullptr;
  QAction* actCloseTab_ = nullptr;
  QAction* actQuit_ = nullptr;
  QAction* actRuffle_ = nullptr;
  QAction* actFlashDir_ = nullptr;
  QAction* actAbout_ = nullptr;
  QAction* actFocus_ = nullptr;
  QActionGroup* engineGroup_ = nullptr;
  QActionGroup* themeGroup_ = nullptr;
  QMap<QString, QAction*> engineActions_;
  QMap<QString, QAction*> themeActions_;
};

BrowserPage::BrowserPage(QWebEngineProfile* profile, MainWindow* owner, bool flash_available)
    : QWebEnginePage(profile, owner), owner_(owner), flashAvailable_(flash_available), view_(nullptr) {}

bool BrowserPage::acceptNavigationRequest(const QUrl& url, NavigationType type, bool isMainFrame) {
  if (isMainFrame && !flashAvailable_) {
    QString scheme = url.scheme().toLower();
    if ((scheme == "http" || scheme == "https" || scheme == "file") &&
        url.path().toLower().endsWith(".swf")) {
      owner_->open_swf(url, this);
      return false;
    }
  }
  return QWebEnginePage::acceptNavigationRequest(url, type, isMainFrame);
}

QWebEnginePage* BrowserPage::createWindow(WebWindowType) {
  return owner_->add_tab(QUrl(), true)->page();
}

bool BrowserPage::certificateError(const QWebEngineCertificateError&) { return true; }

ChromeBridge::ChromeBridge(MainWindow* window) : QObject(window), window_(window) {}

void ChromeBridge::sendState(const QString& payload) { emit stateChanged(payload); }

void ChromeBridge::request_state() { window_->emit_state(); }
void ChromeBridge::new_tab() { window_->new_tab(); }
void ChromeBridge::close_tab(int index) { window_->close_tab(index); }
void ChromeBridge::select_tab(int index) { window_->select_tab(index); }
void ChromeBridge::navigate(const QString& text) { window_->navigate(text); }
void ChromeBridge::go_back() { window_->go_back(); }
void ChromeBridge::go_forward() { window_->go_forward(); }
void ChromeBridge::reload() { window_->reload(); }
void ChromeBridge::stop() { window_->stop(); }
void ChromeBridge::go_home() { window_->go_home(); }
void ChromeBridge::open_file() { window_->open_file(); }
void ChromeBridge::show_menu() { window_->show_app_menu(); }
void ChromeBridge::toggle_theme() { window_->toggle_theme(); }

void ChromeBridge::toggle_ruffle() {
  if (window_->actRuffle_) {
    window_->actRuffle_->setChecked(!window_->actRuffle_->isChecked());
  }
}

void ChromeBridge::minimize() { window_->showMinimized(); }
void ChromeBridge::toggle_maximize() { window_->toggle_maximize(); }
void ChromeBridge::close_window() { window_->close(); }
void ChromeBridge::start_drag() { window_->start_drag(); }

extern "C" int fb_run_app(
    const char* base,
    int port,
    const char* token,
    const char* ruffle_script,
    const char* app_root,
    int flash_available,
    const char* version,
    const char* flash_path,
    const char* source,
    const char* hint) {
  Q_UNUSED(port);
  g_base = QString::fromUtf8(base ? base : "");
  g_token = QString::fromUtf8(token ? token : "");
  g_ruffleScript = QString::fromUtf8(ruffle_script ? ruffle_script : "");
  g_appRoot = QString::fromUtf8(app_root ? app_root : "");
  g_flashAvailable = flash_available != 0;
  g_flashVersion = QString::fromUtf8(version ? version : "");
  g_flashPath = QString::fromUtf8(flash_path ? flash_path : "");
  g_flashSource = QString::fromUtf8(source ? source : "");
  g_flashHint = QString::fromUtf8(hint ? hint : "");

  QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts, true);
  QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling, true);
  QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps, true);
  QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
      Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

  int argc = 0;
  char* argv[] = {nullptr};
  QApplication app(argc, argv);
  app.setApplicationName("FlashBrowser");
  app.setApplicationDisplayName("Flash Browser");
  app.setOrganizationName("FlashBrowser");

  MainWindow window;
  window.show();
  return app.exec();
}
