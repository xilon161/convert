#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QImage>

class QLabel;
class QRadioButton;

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
    void UpdateFileInfo(const QString& path);
    QString GetSelectedFormat() const;

    QLabel* preview_;
    QLabel* file_info_label_;
    QRadioButton* format_bmp_;
    QRadioButton* format_jpeg_;
    QRadioButton* format_png_;
    QImage current_image_;
    QString last_opened_path_;

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
};

#endif // MAINWINDOW_H
