#include "mainwindow.h"

#include <QComboBox>
#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);

    auto* open_button = new QPushButton("Открыть", this);
    auto* save_button = new QPushButton("Сохранить как", this);
    format_ = new QComboBox(this);
    format_->addItems({"PPM", "BMP", "JPEG"});
    preview_ = new QLabel("Превью", this);
    preview_->setAlignment(Qt::AlignCenter);
    preview_->setMinimumSize(400, 300);

    layout->addWidget(open_button);
    layout->addWidget(format_);
    layout->addWidget(save_button);
    layout->addWidget(preview_);

    setCentralWidget(central);

    connect(open_button, &QPushButton::clicked, this, &MainWindow::OnOpenClicked);
    connect(save_button, &QPushButton::clicked, this, &MainWindow::OnSaveClicked);
}

MainWindow::~MainWindow() {}

void MainWindow::OnOpenClicked()
{
    QString path = QFileDialog::getOpenFileName(this, "Открыть изображение", "",
                                                "Изображение (*.ppm *.bmp *.jpg *jpeg)");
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
    QString filter = format + " (*." + format.toLower() + ")";
    QString path = QFileDialog::getSaveFileName(this, "Сохранить как", "", filter);
    if (path.isEmpty()) {
        return;
    }

    bool ok = current_image_.save(path);
    if (!ok) {
        QMessageBox::warning(this, "Ошибка", "Не удалось сохранить изображение");

    }
}
