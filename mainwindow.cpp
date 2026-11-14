#include "mainwindow.h"

#include <QComboBox>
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


    format_ = new QComboBox(this);
    format_->setObjectName("formatComboBox");
    format_->addItems({"BMP", "JPEG", "PNG"});
    preview_ = new QLabel("Превью", this);
    preview_->setObjectName("previewLabel");
    preview_->setAlignment(Qt::AlignCenter);
    preview_->setMinimumSize(400, 300);

    layout->addWidget(open_button);
    layout->addWidget(format_);
    layout->addWidget(save_button);
    layout->addWidget(batch_button);
    layout->addWidget(preview_);

    setCentralWidget(central);

    qDebug() << "Support read formats:" << QImageReader::supportedImageFormats();

    connect(open_button, &QPushButton::clicked, this, &MainWindow::OnOpenClicked);
    connect(save_button, &QPushButton::clicked, this, &MainWindow::OnSaveClicked);
    connect(batch_button, &QPushButton::clicked, this, &MainWindow::OnBatchConvertClicked);
}

MainWindow::~MainWindow() {}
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
    preview_->setPixmap(QPixmap::fromImage(current_image_).scaled(
        preview_->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

void MainWindow::OnSaveClicked()
{
    if (current_image_.isNull()) {
        QMessageBox::warning(this, "Ошибка", "Сначала откройте изображение");
        return;
    }

    QString format = format_->currentText();
    QString extension = format.toLower();

    QString filter = format + " (*." + extension + ")";
    QString path = QFileDialog::getSaveFileName(this, "Сохранить как", "", filter);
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

    QString targetFormat = format_->currentText();
    QString targetExt = targetFormat.toLower();

    QProgressDialog progress("Конвертация...", "Отмена", 0, sourcePaths.size(), this);
    progress.setWindowModality(Qt::WindowModal);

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
