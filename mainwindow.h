#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QImage>
#include <QString>
#include <QVector>

class QLabel;
class QRadioButton;
class QButtonGroup;
class QPushButton;
class QKeyEvent;

// Один элемент пейджера: файл + номер страницы внутри него.
// Обычный файл даёт одну запись, многостраничный TIFF — по записи на страницу
struct PageEntry {
    QString path;
    int page = 0;
    int pageCount = 1;
};

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

protected:
    // Ресайз окна больше не используется для масштабирования превью —
    // за это отвечает eventFilter на label'е. Оставлен для симметрии с базой
    void resizeEvent(QResizeEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    // Перехват QEvent::Resize у превью: layout может доуточнять геометрию
    // label'а ПОСЛЕ resizeEvent окна (модальные диалоги, первый показ)
    bool eventFilter(QObject* watched, QEvent* event) override;
    // Стрелки клавиатуры — листание пейджера. Все кнопки окна с Qt::NoFocus,
    // поэтому клавиши доходят сюда, не перехватываясь виджетами
    void keyPressEvent(QKeyEvent* event) override;

private slots:
    void OnOpenClicked();
    void OnSaveClicked();
    void OnBatchConvertClicked();
    void OnPrevClicked();
    void OnNextClicked();

private:
    void BuildEntries(const QStringList& paths);
    bool LoadEntry(int index);
    void UpdateFileInfo();
    void UpdateNav();
    void UpdatePreview();
    void ResetState();
    QString CurrentPath() const;
    QString GetSelectedFormat() const;

    QLabel* preview_;
    QLabel* file_info_label_;
    QLabel* nav_label_;
    QPushButton* prev_button_;
    QPushButton* next_button_;
    QRadioButton* format_bmp_;
    QRadioButton* format_jpeg_;
    QRadioButton* format_png_;
    QButtonGroup* format_group_;
    QImage current_image_;

    // Пейджер: плоский список (файл, страница). В памяти — только пути,
    // декодируется ровно одна картинка за раз
    QVector<PageEntry> entries_;
    int entry_index_ = -1;
};

#endif // MAINWINDOW_H
