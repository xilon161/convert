#include <QApplication>
#include <QSharedMemory>
#include <QMessageBox>
#include "mainwindow.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    // Проверяем, запущен ли уже экземпляр
    QSharedMemory sharedMemory("ConvertAppInstanceKey");
    if (!sharedMemory.create(1)) {
        QMessageBox::warning(nullptr, "Ошибка",
                             "Программа уже запущена. Закройте её перед повторным запуском.");
        return 1; // выход
    }

    MainWindow window;
    window.show();
    return app.exec();
}
