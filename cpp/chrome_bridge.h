#pragma once

#include <QtCore/QObject>
#include <QtCore/QString>

class MainWindow;

class ChromeBridge : public QObject {
  Q_OBJECT
 public:
  explicit ChromeBridge(MainWindow* window);
  void sendState(const QString& payload);

 signals:
  void stateChanged(const QString& payload);

 public slots:
  void request_state();
  void new_tab();
  void close_tab(int index);
  void select_tab(int index);
  void navigate(const QString& text);
  void go_back();
  void go_forward();
  void reload();
  void stop();
  void go_home();
  void open_file();
  void show_menu();
  void toggle_theme();
  void toggle_ruffle();
  void minimize();
  void toggle_maximize();
  void close_window();
  void start_drag();

 private:
  MainWindow* window_;
};
