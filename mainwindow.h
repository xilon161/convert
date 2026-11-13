#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QImage>

class QLabel;
class QComboBox;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private slots:
    void OnOpenClicked();
    void OnSaveClicked();
    void OnBatchConvertClicked();
private:
    QLabel* preview_;
    QComboBox* format_;
    QImage current_image_;
};
#endif // MAINWINDOW_H
