#include <QApplication>
#include <QLockFile>
#include <QStandardPaths>
#include <QMessageBox>
#include <QDir>
#include "mainwindow.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    // Имя приложения: его показывают системные диалоги и панель задач
    // вместо технического имени таргета "convert"
    QApplication::setApplicationName("Convert");
    QApplication::setOrganizationName("xilon");

    // Единственный экземпляр: QLockFile сам разруливает «мёртвые» локи,
    // если предыдущий процесс упал, — не остаётся призрака, как у QSharedMemory
    QString lockPath = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                       + "/convert.lock";
    QLockFile lock(lockPath);
    lock.setStaleLockTime(0); // мёртвый лок = только процесс-владелец завершился
    if (!lock.tryLock(0)) {
        QMessageBox::warning(nullptr, "Ошибка",
                             "Программа уже запущена. Закройте её перед повторным запуском.");
        return 1;
    }

    MainWindow window;
    window.show();
    return app.exec();
}
