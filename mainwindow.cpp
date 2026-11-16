#include "mainwindow.h"

#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>
#include <QImageReader>
#include <QDebug>
#include <QFileInfo>
#include <QProgressDialog>
#include <QCoreApplication>
#include <QRadioButton>
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QDir>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    this->setObjectName("mainWindow");

    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);

    auto* open_button = new QPushButton("Открыть", this);
    open_button->setObjectName("openButton");
    auto* save_button = new QPushButton("Сохранить как...", this);
    save_button->setObjectName("saveButton");
    auto* batch_button = new QPushButton("Пакетная конвертация", this);
    batch_button->setObjectName("batchButton");

    auto* format_label = new QLabel("Выберите формат для сохранения:", this);
    format_label->setObjectName("formatLabel");

    format_bmp_ = new QRadioButton("BMP", this);
    format_bmp_->setObjectName("formatBmpRadio");
    format_jpeg_ = new QRadioButton("JPEG", this);
    format_jpeg_->setObjectName("formatJpegRadio");
    format_jpeg_->setChecked(true);
    format_png_ = new QRadioButton("PNG", this);
    format_png_->setObjectName("formatPngRadio");

    auto* format_layout = new QHBoxLayout();
    format_layout->addWidget(format_jpeg_);
    format_layout->addWidget(format_bmp_);
    format_layout->addWidget(format_png_);

    auto* format_group = new QButtonGroup(this);
    format_group->addButton(format_jpeg_);
    format_group->addButton(format_bmp_);
    format_group->addButton(format_png_);

    preview_ = new QLabel("Превью", this);
    preview_->setObjectName("previewLabel");
    preview_->setAlignment(Qt::AlignCenter);
    preview_->setMinimumSize(400, 300);

    file_info_label_ = new QLabel("Файл не выбран", this);
    file_info_label_->setObjectName("fileInfoLabel");
    file_info_label_->setWordWrap(true);

    layout->addWidget(open_button);
    layout->addWidget(format_label);
    layout->addLayout(format_layout);

    auto* buttons_layout = new QHBoxLayout();
    buttons_layout->addWidget(save_button);
    buttons_layout->addWidget(batch_button);
    layout->addLayout(buttons_layout);

    layout->addWidget(preview_);
    layout->addWidget(file_info_label_);

    setCentralWidget(central);

    qDebug() << "Support read formats:" << QImageReader::supportedImageFormats();

    connect(open_button, &QPushButton::clicked, this, &MainWindow::OnOpenClicked);
    connect(save_button, &QPushButton::clicked, this, &MainWindow::OnSaveClicked);
    connect(batch_button, &QPushButton::clicked, this, &MainWindow::OnBatchConvertClicked);
    this->setAcceptDrops(true);
}

MainWindow::~MainWindow() {}

QString MainWindow::GetSelectedFormat() const {
    if (format_jpeg_->isChecked()) return "JPEG";
    if (format_bmp_->isChecked()) return "BMP";
    if (format_png_->isChecked()) return "PNG";
    return "JPEG";
}

void MainWindow::UpdateFileInfo(const QString& path)
{
    if (path.isEmpty() || current_image_.isNull()) {
        file_info_label_->setText("Файл не выбран");
        return;
    }

    QFileInfo info(path);
    QString text = QString(
                       "Файл: %1\n"
                       "Формат: %2\n"
                       "Размер: %3 КБ\n"
                       "Путь: %4"
                       )
                       .arg(info.fileName())
                       .arg(info.suffix().toUpper())
                       .arg(info.size() / 1024)
                       .arg(info.absolutePath());

    file_info_label_->setText(text);
}

void MainWindow::OnOpenClicked()
{
    QString path = QFileDialog::getOpenFileName(this, "Открыть изображение", "",
                                                "Изображение (*.png *.jpg *.jpeg *.jfif *.bmp *.webp *.gif *.ppm)");
    if (path.isEmpty()) {
        return;
    }
    QImage image(path);
    if (image.isNull()) {
        QMessageBox::warning(this, "Ошибка", "Не удалось открыть изображение");
        return;
    }

    current_image_ = image;
    last_opened_path_ = path;
    UpdateFileInfo(path);
    preview_->setPixmap(QPixmap::fromImage(current_image_).scaled(
        preview_->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

void MainWindow::OnSaveClicked()
{
    if (current_image_.isNull()) {
        QMessageBox::warning(this, "Ошибка", "Сначала откройте изображение");
        return;
    }

    QString format = GetSelectedFormat();
    QString extension = format.toLower();

    QString filter = format + " (*." + extension + ")";

    QString defaultName;
    if (!last_opened_path_.isEmpty()) {
        QFileInfo info(last_opened_path_);
        defaultName = info.completeBaseName() + "." + extension;
    }

    QString startDir = last_opened_path_.isEmpty()
                           ? QDir::homePath()
                           : QFileInfo(last_opened_path_).absolutePath();

    QString path = QFileDialog::getSaveFileName(this, "Сохранить как", startDir + "/" + defaultName, filter);

    if (path.isEmpty()) {
        return;
    }

    bool ok = false;

    if (path.endsWith(".jfif", Qt::CaseInsensitive)) {
        ok = current_image_.save(path, "JPEG");
    } else {
        ok = current_image_.save(path);
    }
    if (!ok) {
        QMessageBox::warning(this, "Ошибка", "Не удалось сохранить изображение");
    } else {
        QMessageBox::information(this, "Успешно", "Изображение успешно сохранено\n" + path);
        current_image_ = QImage();
        last_opened_path_.clear();
        preview_->setText("Превью");
        preview_->setPixmap(QPixmap());
        file_info_label_->setText("Файл не выбран");
    }
}

void MainWindow::OnBatchConvertClicked() {
    QStringList sourcePaths = QFileDialog::getOpenFileNames(this, "Выберите изображения", "",
                                                            "Изображение (*.png *.jpg *.jpeg *.jfif *.bmp *.webp *.gif *.ppm)");
    if (sourcePaths.isEmpty()) {
        return;
    }

    QString outputDir = QFileDialog::getExistingDirectory(this, "Выбрать папку для сохранения");
    if (outputDir.isEmpty()) {
        return;
    }

    QString targetFormat = GetSelectedFormat();
    QString targetExt = targetFormat.toLower();

    QProgressDialog progress("Конвертация...", "Отмена", 0, sourcePaths.size(), this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setObjectName("batchProgressDialog");
    if (auto* cancelBtn = progress.findChild<QPushButton*>()) {
        cancelBtn->setObjectName("batchCancelButton");
    }

    int successCount = 0;
    int errorCount = 0;

    for (int i = 0; i < sourcePaths.size(); ++i) {
        if (progress.wasCanceled()) {
            break;
        }

        QString sourcePath = sourcePaths[i];
        progress.setLabelText("Обработка: " + QFileInfo(sourcePath).fileName());
        progress.setValue(i);
        QCoreApplication::processEvents();

        QImage image(sourcePath);
        if (image.isNull()) {
            ++errorCount;
            continue;
        }

        QFileInfo info(sourcePath);
        QString newName = info.completeBaseName() + "." + targetExt;
        QString newPath = outputDir + "/" + newName;

        bool ok = false;
        if (targetFormat == "JPEG") {
            ok = image.save(newPath, "JPEG");
        } else {
            ok = image.save(newPath);
        }

        if (ok) {
            ++successCount;
        } else {
            ++errorCount;
        }
    }

    progress.setValue(sourcePaths.size());

    QString message = QString("Успешно конвертировано: %1\nОшибок: %2")
                          .arg(successCount).arg(errorCount);
    QMessageBox::information(this, "Результат", message);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent *event) {
    const QList<QUrl> urls = event->mimeData()->urls();
    if (urls.isEmpty()) {
        return;
    }
    QString filePath = urls.first().toLocalFile();
    if (filePath.isEmpty()) {
        return;
    }
    QImage image(filePath);
    if (image.isNull()) {
        QMessageBox::warning(this, "Ошибка", "Не удалось открыть изображение");
        return;
    }
    current_image_ = image;
    last_opened_path_ = filePath;
    UpdateFileInfo(filePath);
    preview_->setPixmap(QPixmap::fromImage(current_image_).scaled(
        preview_->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
}
