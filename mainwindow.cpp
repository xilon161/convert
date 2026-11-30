#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <gdiplus.h>
#include <memory>
#include <cwchar>

#ifdef _MSC_VER
#pragma comment(lib, "gdiplus.lib")
#endif

#include "mainwindow.h"
#include "version.h"

#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>
#include <QImageReader>
#include <QFileInfo>
#include <QProgressDialog>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QRadioButton>
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QDir>
#include <QGroupBox>
#include <QFrame>
#include <QKeyEvent>
#include <QVector>
#include <QHash>
#include <QTimer>
#include <functional>
#include <algorithm>
#include <QPainter>
#include <QInputDialog>
#include <QLineEdit>

// QLabel с подавленным sizeHint: layout не учитывает размер картинки
// при раздаче места. Растягивается только фактором stretch в addWidget(preview_, 1)
class PreviewLabel : public QLabel
{
public:
    using QLabel::QLabel;

    QSize sizeHint() const override { return {10, 10}; }
    QSize minimumSizeHint() const override { return {0, 0}; }
};

namespace {

const char* kImageFilter =
    "Изображение (*.png *.jpg *.jpeg *.jfif *.bmp *.webp *.gif *.ppm *.tif *.tiff)";

const QStringList kImageExts = {
    "png", "jpg", "jpeg", "jfif", "bmp", "webp", "gif", "ppm", "tif", "tiff"
};

// Расширения, эквивалентные формату JPEG. Используется ТОЛЬКО для нормализации
// имени при «Сохранить как»: если пользователь вписал photo.jpg — не задваиваем.
// В проверках «уже в целевом формате» НЕ используется: jfif и jpg должны
// реально пересохраняться в .jpeg (см. комментарий в OnSaveAllClicked)
const QStringList kJpegExts = { "jpg", "jpeg", "jfif" };

bool IsTiff(const QString& suffix)
{
    const QString s = suffix.toLower();
    return s == "tif" || s == "tiff";
}

// Сколько страниц у файла: у TIFF считаем через QImageReader,
// у остальных форматов всегда 1
int CountPages(const QString& path)
{
    if (!IsTiff(QFileInfo(path).suffix())) {
        return 1;
    }
    QImageReader reader(path);
    int n = reader.imageCount();
    return (n > 1) ? n : 1;
}

// Разбор спецификации страниц: "2", "1-5", "2,5,9", "1-3,7,10-12".
// Возвращает 0-базированные номера (как у jumpToImage) или пустой список,
// если спецификация невалидна. Пустые части ("1,,2") отсекаются сами:
// toInt не распознаёт пустую строку, SkipEmptyParts не нужен
QVector<int> ParsePageSpec(const QString& spec, int totalPages)
{
    QVector<int> result;

    const QStringList parts = spec.split(',');
    for (QString part : parts) {
        part = part.trimmed();

        if (part.contains('-')) {
            const QStringList range = part.split('-');
            if (range.size() != 2) {
                return {};
            }
            bool okA = false, okB = false;
            const int a = range[0].toInt(&okA);
            const int b = range[1].toInt(&okB);
            if (!okA || !okB || a < 1 || b > totalPages || a > b) {
                return {};
            }
            for (int i = a; i <= b; ++i) {
                result.push_back(i - 1);
            }
        } else {
            bool ok = false;
            const int n = part.toInt(&ok);
            if (!ok || n < 1 || n > totalPages) {
                return {};
            }
            result.push_back(n - 1);
        }
    }

    // Порядок по возрастанию, без повторов: "3,1" даёт те же файлы, что "1,3"
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

// Итог сохранения одного исходного файла
struct SaveResult {
    int saved = 0;
    int skipped = 0;
    QStringList failed;
};

// Callback прогресса: возвращает false — прекратить сохранение (отмена)
using PageCallback = std::function<bool(int, int)>;

// Единая точка сохранения: одиночное изображение или страницы TIFF.
// sourcePath   — исходный файл
// outputBase   — путь результата БЕЗ расширения (например "C:/out/unit")
// format       — "JPEG" / "BMP" / "PNG"
// fileExt      — расширение результата ("jpeg", "bmp", "png")
// onPage       — callback прогресса onPage(page, pageCount); false = прервать
// overwrite    — true: перезаписывать (для «Сохранить как»/«Сохранить все»,
//                где уже предупредили), false: пропускать существующие
//                (для пакетного режима)
// pagesToSave  — 0-базированные номера страниц; пустой список = все страницы

QImage FlattenAlpha(const QImage& image, const QString& format)
{
    if (!image.hasAlphaChannel() || (format != "JPEG" && format != "BMP")) {
        return image;
    }
    QImage flat(image.size(), QImage::Format_RGB888);
    flat.fill(Qt::white);
    QPainter p(&flat);
    p.drawImage(0, 0, image);
    p.end();
    return flat;
}

SaveResult SaveImageFile(const QString& sourcePath, const QString& outputBase,
                         const QString& format, const QString& fileExt,
                         const PageCallback& onPage = {},
                         bool overwrite = false,
                         const QVector<int>& pagesToSave = {})
{
    SaveResult result;
    int pageCount = CountPages(sourcePath);

    // Пустой список = все страницы: старые вызовы («Сохранить все»,
    // пакетный режим) работают как раньше
    QVector<int> pages = pagesToSave;
    if (pages.isEmpty()) {
        pages.reserve(pageCount);
        for (int i = 0; i < pageCount; ++i) {
            pages.push_back(i);
        }
    }

    QImageReader reader(sourcePath);
    // Ширина номера — по ВСЕМУ файлу: страница 2 из 12 сохранится
    // как _02, чтобы имена сортировались единообразно
    int width = QString::number(pageCount).length();

    for (int page : pages) {
        if (page < 0 || page >= pageCount) {
            continue; // защита от кривого списка — пропускаем, не падаем
        }

        if (onPage && !onPage(page, pageCount)) {
            break; // пользователь отменил — прекращаем сохранение этого файла
        }

        if (pageCount > 1) {
            reader.jumpToImage(page);
        }
        QImage image = reader.read();
        if (image.isNull()) {
            result.failed << QFileInfo(sourcePath).fileName()
            + QString(" (страница %1)").arg(page + 1);
            continue;
        }

        // Именование: unit.tiff -> unit_01.jpeg, unit_02.jpeg...;
        // одна страница -> unit.jpeg. Номер совпадает с пейджером
        QString name;
        if (pageCount > 1) {
            name = QString("%1_%2.%3")
            .arg(outputBase)
                .arg(page + 1, width, 10, QLatin1Char('0'))
                .arg(fileExt);
        } else {
            name = outputBase + "." + fileExt;
        }

        if (!overwrite && QFileInfo::exists(name)) {
            ++result.skipped;
            continue;
        }

        if (FlattenAlpha(image, format).save(name, format.toLatin1().constData())) {
            ++result.saved;
        } else {
            result.failed << QFileInfo(name).fileName();
        }
    }
    return result;
}

// --- Многостраничный TIFF ------------------------------------------------
//
// QImageWriter для TIFF страницы НЕ дописывает: каждый write() открывает
// файл заново в режиме "w" и затирает прежнее содержимое. Многостраничный
// TIFF на Windows пишем через GDI+:
//   первая страница — Save(MultiFrame), далее SaveAdd(FrameDimensionPage),
//   финал — SaveAdd(Flush). Сжатие LZW, иначе несжатый скан — сотни МБ.
//
// ВАЖНО про заголовки GDI+: в этом SDK константы Encoder*, EncoderValue*
// объявлены ВНУТРИ namespace Gdiplus — обращение к ним без префикса
// не компилируется (C2065). PixelFormat24bppRGB наоборот — макрос
// из gdipluspixelformats.h, с префиксом Gdiplus:: не компилируется
// (C2059/C2062). Поэтому у каждого имени свой правильный вид.

ULONG_PTR gdiplusToken = 0;

bool EnsureGdiplus()
{
    if (gdiplusToken != 0) {
        return true;
    }
    Gdiplus::GdiplusStartupInput input;
    return Gdiplus::GdiplusStartup(&gdiplusToken, &input, nullptr) == Gdiplus::Ok;
}

// CLSID TIFF-энкодера ищем по MIME-типу — не по индексу в списке энкодеров
int GetTiffEncoderClsid(CLSID* clsid)
{
    UINT num = 0, size = 0;
    if (Gdiplus::GetImageEncodersSize(&num, &size) != Gdiplus::Ok || size == 0) {
        return -1;
    }
    QByteArray buf(int(size), 0);
    auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    if (Gdiplus::GetImageEncoders(num, size, encoders) != Gdiplus::Ok) {
        return -1;
    }
    for (UINT i = 0; i < num; ++i) {
        if (wcscmp(encoders[i].MimeType, L"image/tiff") == 0) {
            *clsid = encoders[i].Clsid;
            return int(i);
        }
    }
    return -1;
}

// Палитра 256 оттенков серого для 8-битных страниц. ColorPalette —
// структура переменной длины: память под 256 входов выделяем вручную.
// PixelFormat8bppGray энкодер GDI+ ненадёжен (может молча конвертнуть
// в 24bpp), поэтому 8 бит пишем как 8bppIndexed с серой палитрой —
// энкодер сохраняет его как есть.
// ARGB напрямую не используем: в некоторых SDK имя глобально не объявлено.
// Цвет считаем вручную — DWORD формата 0xAARRGGBB (alpha, red, green, blue),
// для серого красный=зелёный=синий=номеру оттенка
std::unique_ptr<Gdiplus::ColorPalette, void(*)(Gdiplus::ColorPalette*)>
MakeGrayPalette()
{
    const size_t bytes =
        sizeof(Gdiplus::ColorPalette) + 255 * sizeof(UINT);
    auto* pal = static_cast<Gdiplus::ColorPalette*>(::operator new(bytes));
    pal->Count = 256;
    pal->Flags = 0;
    for (UINT i = 0; i < 256; ++i) {
        pal->Entries[i] = (UINT(0xFF) << 24) | (i << 16) | (i << 8) | i;
    }
    return {pal, [](Gdiplus::ColorPalette* p) { ::operator delete(p); }};
}

// Итог пересборки TIFF
struct TiffSaveResult {
    int saved = 0;
    int failed = 0;
    bool canceled = false;
    QStringList failedNames; // файлы/страницы, которые записать не удалось
};

// Источник одной страницы: файл + номер страницы внутри него.
// Склейка собирает список таких источников; удаление страниц —
// тот же список, но все записи из одного файла
struct PageSource {
    QString path;
    int page = 0;
};

// Пишет страницы из списка источников sources в outPath.
// sources — пары (файл, 0-базированный номер страницы), порядок как задан.
// onPage(step, count) — callback прогресса; false = отмена.
// Служит и удалению страниц (все записи из одного файла),
// и склейке (записи из многих файлов в порядке выбора).
// Серые страницы пишутся 8 битами (как у исходных сканов),
// цветные — 24 битами; TIFF разрешает разные форматы на страницах
bool WriteTiffPages(const QVector<PageSource>& sources, const QString& outPath,
                    const PageCallback& onPage,
                    TiffSaveResult* result)
{
    *result = {};

    if (sources.isEmpty()) {
        return false;
    }
    if (!EnsureGdiplus()) {
        result->failed = sources.size();
        return false;
    }
    CLSID clsid;
    if (GetTiffEncoderClsid(&clsid) < 0) {
        result->failed = sources.size();
        return false;
    }

    const std::wstring wpath = outPath.toStdWString();

    // Параметры энкодера: сжатие LZW + SaveFlag. Значение флага меняется
    // по ходу записи: MultiFrame -> FrameDimensionPage -> Flush.
    // ep хранит УКАЗАТЕЛЬ на flag, значение читается при каждом вызове.
    // compression без const: Parameter.Value ожидает void*, а не const ULONG*
    ULONG flag = 0;
    ULONG compression = Gdiplus::EncoderValueCompressionLZW;
    Gdiplus::EncoderParameters ep;
    ep.Count = 2;
    ep.Parameter[0].Guid = Gdiplus::EncoderSaveFlag;
    ep.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
    ep.Parameter[0].NumberOfValues = 1;
    ep.Parameter[0].Value = &flag;
    ep.Parameter[1].Guid = Gdiplus::EncoderCompression;
    ep.Parameter[1].Type = Gdiplus::EncoderParameterValueTypeLong;
    ep.Parameter[1].NumberOfValues = 1;
    ep.Parameter[1].Value = &compression;

    // SaveAdd привязан к тому же Image, который делал Save: объект первой
    // страницы должен жить до конца записи. Bitmap-обёртка НЕ владеет
    // пикселями, поэтому буфер firstPage держим живым до финала
    QImage firstPage;
    std::unique_ptr<Gdiplus::Bitmap> master;
    bool savedFirst = false;
    auto palette = MakeGrayPalette();

    // Читаем источники по одному. При смене файла — пересоздаём reader
    // и считаем страницы файла заново
    QImageReader reader;
    int pageCount = 1;

    for (int step = 0; step < sources.size(); ++step) {
        const PageSource& src = sources[step];
        if (onPage && !onPage(step, sources.size())) {
            result->canceled = true;
            break;
        }

        if (reader.fileName() != src.path) {
            reader.setFileName(src.path);
            pageCount = CountPages(src.path);
        }

        if (src.page < 0 || src.page >= pageCount) {
            // защита от кривого списка — пропускаем, не падаем
            ++result->failed;
            result->failedNames << QFileInfo(src.path).fileName()
                                       + QString(" (страница %1)").arg(src.page + 1);
            continue;
        }
        if (pageCount > 1) {
            reader.jumpToImage(src.page);
        }
        const QImage pageImg = reader.read();
        if (pageImg.isNull()) {
            ++result->failed;
            result->failedNames << QFileInfo(src.path).fileName()
                                       + QString(" (страница %1)").arg(src.page + 1);
            continue;
        }

        // allGray() честно проверяет все пиксели: если в «цветной»
        // странице каналы равны, она тоже пойдёт в 8 бит.
        // Format_Grayscale8 — 1 байт на пиксель, строки выровнены
        // по 4 байта — требование GDI+ соблюдено
        const bool gray = pageImg.allGray();
        const QImage prep = gray
                                ? pageImg.convertToFormat(QImage::Format_Grayscale8)
                                : pageImg.convertToFormat(QImage::Format_BGR888);

        // 24bpp у GDI+ — порядок байт B,G,R: это ровно QImage::Format_BGR888.
        // 8 бит — PixelFormat8bppIndexed + серая палитра (см. MakeGrayPalette)
        if (!master) {
            firstPage = prep;
            master.reset(new Gdiplus::Bitmap(
                firstPage.width(), firstPage.height(), firstPage.bytesPerLine(),
                gray ? PixelFormat8bppIndexed : PixelFormat24bppRGB,
                reinterpret_cast<BYTE*>(firstPage.bits())));
            if (gray) {
                master->SetPalette(palette.get());
            }
            flag = Gdiplus::EncoderValueMultiFrame;
            if (master->Save(wpath.c_str(), &clsid, &ep) == Gdiplus::Ok) {
                savedFirst = true;
                ++result->saved;
            } else {
                ++result->failed;
                master.reset();
                firstPage = QImage();
                break; // первая страница не записалась — дальше нет смысла
            }
        } else {
            // Без const: у константного QImage bits() даёт const uchar*,
            // а GDI+ нужен мутабельный BYTE* — иначе C2440
            QImage page8or24 = prep;
            Gdiplus::Bitmap bmp(page8or24.width(), page8or24.height(),
                                page8or24.bytesPerLine(),
                                gray ? PixelFormat8bppIndexed : PixelFormat24bppRGB,
                                reinterpret_cast<BYTE*>(page8or24.bits()));
            if (gray) {
                bmp.SetPalette(palette.get());
            }
            flag = Gdiplus::EncoderValueFrameDimensionPage;
            if (master->SaveAdd(&bmp, &ep) == Gdiplus::Ok) {
                ++result->saved;
            } else {
                ++result->failed;
            }
        }
    }

    // Flush обязателен: без него TIFF не финализируется. Выполняем и при
    // отмене — частичный файл остаётся валидным TIFF с записанными страницами
    if (master && savedFirst) {
        flag = Gdiplus::EncoderValueFlush;
        master->SaveAdd(&ep);
    }
    // Порядок освобождения важен: сначала Bitmap, затем его буфер
    master.reset();
    firstPage = QImage();
    return !result->canceled && result->failed == 0;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setObjectName("mainWindow");
    setWindowTitle(QString("Convert %1").arg(APP_VERSION_STR));
    setMinimumSize(560, 560);

    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);

    // --- Блок «Файл» ---
    auto* file_group = new QGroupBox("Файл", this);
    file_group->setObjectName("fileGroup");
    auto* file_layout = new QVBoxLayout(file_group);
    file_layout->setSpacing(8);

    auto* open_button = new QPushButton("Открыть...", this);
    open_button->setObjectName("openButton");
    // NoFocus: кнопки не забирают клавиатурный фокус — стрелки всегда
    // всплывают до keyPressEvent окна и листают пейджер
    open_button->setFocusPolicy(Qt::NoFocus);

    file_info_label_ = new QLabel("Файл не выбран", this);
    file_info_label_->setObjectName("fileInfoLabel");
    file_info_label_->setWordWrap(true);

    file_layout->addWidget(open_button);
    file_layout->addWidget(file_info_label_);

    // --- Блок «Превью» ---
    preview_ = new PreviewLabel("Превью", this);
    preview_->setObjectName("previewLabel");
    preview_->setAlignment(Qt::AlignCenter);
    preview_->setFrameShape(QFrame::StyledPanel);
    // Ignored: layout отдаёт превью всё свободное место, не глядя на картинку;
    // иначе большая картинка выдавливает соседние блоки
    preview_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    preview_->setScaledContents(false); // масштабируем сами в UpdatePreview
    // Фильтр: пересчёт масштаба при любом изменении геометрии label'а
    preview_->installEventFilter(this);

    // --- Навигация: плоский пейджер (файлы + страницы TIFF) ---
    prev_button_ = new QPushButton("◀", this);
    prev_button_->setObjectName("navPrevButton");
    prev_button_->setToolTip("Предыдущая страница (стрелка влево)");
    prev_button_->setEnabled(false);
    prev_button_->setFocusPolicy(Qt::NoFocus);

    nav_label_ = new QLabel(this);
    nav_label_->setObjectName("navLabel");
    nav_label_->setAlignment(Qt::AlignCenter);

    next_button_ = new QPushButton("▶", this);
    next_button_->setObjectName("navNextButton");
    next_button_->setToolTip("Следующая страница (стрелка вправо)");
    next_button_->setEnabled(false);
    next_button_->setFocusPolicy(Qt::NoFocus);

    auto* nav_layout = new QHBoxLayout();
    nav_layout->addWidget(prev_button_);
    nav_layout->addWidget(nav_label_, 1);
    nav_layout->addWidget(next_button_);

    // --- Блок «Сохранение» ---
    auto* save_group = new QGroupBox("Сохранение", this);
    save_group->setObjectName("saveGroup");
    auto* save_layout = new QVBoxLayout(save_group);
    save_layout->setSpacing(8);

    auto* format_label = new QLabel("Формат для сохранения:", this);
    format_label->setObjectName("formatLabel");

    // NoFocus на радиокнопках: нет рамки фокуса и нет перехвата стрелок
    // под смену выбора в группе. Выбор формата — мышью
    format_bmp_ = new QRadioButton("BMP", this);
    format_bmp_->setObjectName("formatBmpRadio");
    format_bmp_->setFocusPolicy(Qt::NoFocus);

    format_jpeg_ = new QRadioButton("JPEG", this);
    format_jpeg_->setObjectName("formatJpegRadio");
    format_jpeg_->setChecked(true);
    format_jpeg_->setFocusPolicy(Qt::NoFocus);

    format_png_ = new QRadioButton("PNG", this);
    format_png_->setObjectName("formatPngRadio");
    format_png_->setFocusPolicy(Qt::NoFocus);

    format_group_ = new QButtonGroup(this);
    format_group_->addButton(format_jpeg_);
    format_group_->addButton(format_bmp_);
    format_group_->addButton(format_png_);

    auto* format_layout = new QHBoxLayout();
    format_layout->addWidget(format_jpeg_);
    format_layout->addWidget(format_bmp_);
    format_layout->addWidget(format_png_);
    format_layout->addStretch();

    auto* buttons_layout = new QHBoxLayout();
    buttons_layout->setSpacing(8);
    auto* save_button = new QPushButton("Сохранить как...", this);
    save_button->setObjectName("saveButton");
    save_button->setFocusPolicy(Qt::NoFocus);

    // Сохранить всё содержимое пейджера в выбранную папку —
    // без повторного выбора файлов
    auto* save_all_button = new QPushButton("Сохранить все...", this);
    save_all_button->setObjectName("saveAllButton");
    save_all_button->setFocusPolicy(Qt::NoFocus);

    // Удаление страниц TIFF: пересборка в НОВЫЙ файл, оригинал не трогаем
    auto* delete_button = new QPushButton("Удалить страницы...", this);
    delete_button->setObjectName("deletePagesButton");
    delete_button->setFocusPolicy(Qt::NoFocus);

    // Склейка нескольких файлов в один многостраничный TIFF
    auto* merge_button = new QPushButton("Склеить в TIFF...", this);
    merge_button->setObjectName("mergeTiffButton");
    merge_button->setFocusPolicy(Qt::NoFocus);

    buttons_layout->addWidget(save_button);
    buttons_layout->addWidget(save_all_button);
    buttons_layout->addWidget(delete_button);
    buttons_layout->addWidget(merge_button);

    save_layout->addWidget(format_label);
    save_layout->addLayout(format_layout);
    save_layout->addLayout(buttons_layout);

    // --- Сборка ---
    layout->addWidget(file_group);
    layout->addWidget(preview_, 1); // stretch=1: превью забирает всё свободное место
    layout->addLayout(nav_layout);
    layout->addWidget(save_group);

    setCentralWidget(central);

    connect(open_button, &QPushButton::clicked, this, &MainWindow::OnOpenClicked);
    connect(save_button, &QPushButton::clicked, this, &MainWindow::OnSaveClicked);
    connect(save_all_button, &QPushButton::clicked, this, &MainWindow::OnSaveAllClicked);
    connect(delete_button, &QPushButton::clicked, this, &MainWindow::OnDeletePages);
    connect(merge_button, &QPushButton::clicked, this, &MainWindow::OnMergeTiff);
    connect(prev_button_, &QPushButton::clicked, this, &MainWindow::OnPrevClicked);
    connect(next_button_, &QPushButton::clicked, this, &MainWindow::OnNextClicked);
    setAcceptDrops(true);
}

// Освобождаем GDI+, если за сессию он понадобился (удаление/склейка страниц TIFF)
MainWindow::~MainWindow()
{
    if (gdiplusToken != 0) {
        Gdiplus::GdiplusShutdown(gdiplusToken);
        gdiplusToken = 0;
    }
}

QString MainWindow::GetSelectedFormat() const
{
    if (format_jpeg_->isChecked()) return "JPEG";
    if (format_bmp_->isChecked()) return "BMP";
    if (format_png_->isChecked()) return "PNG";
    return "JPEG";
}

// Путь текущей записи; пустая строка, если ничего не открыто
QString MainWindow::CurrentPath() const
{
    return (entry_index_ >= 0 && entry_index_ < entries_.size())
    ? entries_[entry_index_].path
    : QString();
}

// Разворачиваем набор файлов в плоский список записей:
// каждый файл — 1 запись, многостраничный TIFF — по записи на страницу.
// В памяти остаются только пути, картинок нет
void MainWindow::BuildEntries(const QStringList& paths)
{
    entries_.clear();
    for (const QString& p : paths) {
        int n = CountPages(p);
        for (int page = 0; page < n; ++page) {
            entries_.push_back({p, page, n});
        }
    }
    entry_index_ = entries_.isEmpty() ? -1 : 0;
}

// Декодирует только текущую запись: память постоянна — ровно одна картинка.
// Битые файлы выбрасываются из пейджера целиком, листание продолжается
// со следующей записи
bool MainWindow::LoadEntry(int index)
{
    if (index < 0 || index >= entries_.size()) {
        return false;
    }

    QGuiApplication::setOverrideCursor(Qt::WaitCursor);

    // Копия: entries_ может быть изменён ниже, а запись уже не будет валидна
    const PageEntry entry = entries_[index];
    QImageReader reader(entry.path);
    if (entry.pageCount > 1) {
        reader.jumpToImage(entry.page); // чтение одной страницы TIFF
    }
    QImage image = reader.read();

    QGuiApplication::restoreOverrideCursor();

    if (image.isNull()) {
        // Файл не читается (битые данные, подделанное расширение):
        // сначала убираем ВСЕ его записи из пейджера, и только потом
        // решаем, что сообщить пользователю — от этого зависит,
        // остались ли записи для листания
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                      [&entry](const PageEntry& e) { return e.path == entry.path; }),
                       entries_.end());

        if (entries_.isEmpty()) {
            // Битым был единственный файл: пейджер пуст, продолжать нечего
            QMessageBox::warning(this, "Ошибка",
                                 "Не удалось открыть изображение:\n" + entry.path);
            ResetState();
            return false;
        }

        QMessageBox::warning(this, "Пропуск файла",
                             "Не удалось открыть изображение:\n" + entry.path
                                 + "\n\nЗапись пропущена, листание продолжится со следующей.");

        if (index >= entries_.size()) {
            index = entries_.size() - 1; // удалили хвост — остаёмся на последней
        }
        return LoadEntry(index); // тот же индекс теперь указывает на следующую запись
    }

    entry_index_ = index;
    current_image_ = image; // присваивание освобождает предыдущую картинку
    UpdateFileInfo();
    UpdateNav();
    // Отложенный вызов: если геометрия превью не менялась, QEvent::Resize
    // не придёт, а pixmap ещё не отмасштабирован
    QTimer::singleShot(0, this, &MainWindow::UpdatePreview);
    return true;
}

void MainWindow::UpdateFileInfo()
{
    if (entry_index_ < 0 || entry_index_ >= entries_.size()) {
        file_info_label_->setText("Файл не выбран");
        return;
    }

    const PageEntry& e = entries_[entry_index_];
    QFileInfo info(e.path);

    // Строка про страницу — только у многостраничного TIFF
    QString pagePart;
    if (e.pageCount > 1) {
        pagePart = QString("\nСтраница: %1 из %2").arg(e.page + 1).arg(e.pageCount);
    }

    QString text = QString(
                       "Файл: %1\n"
                       "Формат: %2\n"
                       "Размер: %3 КБ%4\n"
                       "Путь: %5")
                       .arg(info.fileName())
                       .arg(info.suffix().toUpper())
                       .arg(info.size() / 1024)
                       .arg(pagePart)
                       .arg(info.absolutePath());

    file_info_label_->setText(text);
}

void MainWindow::UpdateNav()
{
    bool have = entry_index_ >= 0 && !entries_.isEmpty();
    prev_button_->setEnabled(have && entry_index_ > 0);
    next_button_->setEnabled(have && entry_index_ + 1 < entries_.size());
    nav_label_->setText(have && entries_.size() > 1
                            ? QString("%1 / %2").arg(entry_index_ + 1).arg(entries_.size())
                            : QString());
}

// Масштабирование строго по contentsRect(): рамка не входит в область изображения.
// KeepAspectRatio гарантирует полное вхождение картинки в область.
//
// Порядок операций важен для памяти: сначала ужимаем QImage (в миллионы раз
// меньше исходника), и только маленький результат превращаем в QPixmap.
// Обратный порядок — fromImage(current_image_).scaled(...) — создавал
// полноразмерную копию декодированного изображения на каждый показ
// и каждый ресайз окна (для 11384x4221 это ~183 МБ на копию)
void MainWindow::UpdatePreview()
{
    if (current_image_.isNull()) {
        preview_->setText("Превью");
        preview_->setPixmap(QPixmap());
        return;
    }

    QSize area = preview_->contentsRect().size();
    if (area.isEmpty()) {
        return;
    }

    preview_->setPixmap(QPixmap::fromImage(
        current_image_.scaled(area, Qt::KeepAspectRatio,
                              Qt::SmoothTransformation)));
}

void MainWindow::ResetState()
{
    current_image_ = QImage();
    entries_.clear();
    entry_index_ = -1;
    preview_->setText("Превью");
    preview_->setPixmap(QPixmap());
    file_info_label_->setText("Файл не выбран");
    UpdateNav();
}

void MainWindow::OnPrevClicked() { LoadEntry(entry_index_ - 1); }
void MainWindow::OnNextClicked() { LoadEntry(entry_index_ + 1); }

// Стрелки дублируют кнопки ◀ ▶. Все фокусируемые виджеты окна с NoFocus,
// поэтому клавиши доходят сюда, а не к кнопкам/радиогруппе
void MainWindow::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Left && prev_button_->isEnabled()) {
        OnPrevClicked();
        return;
    }
    if (event->key() == Qt::Key_Right && next_button_->isEnabled()) {
        OnNextClicked();
        return;
    }
    QMainWindow::keyPressEvent(event);
}

// Перехват QEvent::Resize у превью: покрывает «поздние» пересчёты layout'а,
// после которых resizeEvent окна уже не приходит
bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == preview_ && event->type() == QEvent::Resize) {
        QTimer::singleShot(0, this, &MainWindow::UpdatePreview);
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::OnOpenClicked()
{
    // Мультивыбор: выбранный список файлов становится списком пейджера
    QStringList paths = QFileDialog::getOpenFileNames(this, "Открыть изображения", "",
                                                      kImageFilter);
    if (paths.isEmpty()) {
        return;
    }
    BuildEntries(paths);
    if (LoadEntry(0) && entries_.size() > 1) {
        QMessageBox::information(this, "Открыто",
                                 QString("Выбрано страниц: %1.\n"
                                         "Листайте кнопками ◀ ▶ или стрелками ← →.").arg(entries_.size()));
    }
}

void MainWindow::OnSaveClicked()
{
    QString currentPath = CurrentPath();
    if (current_image_.isNull() || currentPath.isEmpty()) {
        QMessageBox::warning(this, "Ошибка", "Сначала откройте изображение");
        return;
    }

    QString format = GetSelectedFormat();
    // jpeg вместо jpg: госуслуги и часть госпабликов не принимают jfif,
    // а .jpeg принимают везде. По содержимому это тот же формат
    QString fileExt = (format == "JPEG") ? "jpeg" : format.toLower();

    QString filter = format + " (*." + fileExt + ")";

    QFileInfo srcInfo(currentPath);
    QString defaultName = srcInfo.completeBaseName() + "." + fileExt;
    QString startDir = srcInfo.absolutePath();

    QString path = QFileDialog::getSaveFileName(this, "Сохранить как",
                                                startDir + "/" + defaultName, filter);

    if (path.isEmpty()) {
        return;
    }

    // Нормализация расширения: пустое — дописать; чужое — заменить.
    // Знакомое JPEG-расширение (jpg/jpeg/jfif) оставляем как вписал пользователь
    QFileInfo fi(path);
    QString ext = fi.suffix().toLower();
    bool isJpegName = kJpegExts.contains(ext);

    if (ext.isEmpty()) {
        path += "." + fileExt;
    } else if (format == "JPEG") {
        if (!isJpegName) {
            path.chop(ext.length());
            path += fileExt;
        }
    } else if (ext != format.toLower()) {
        path.chop(ext.length());
        path += fileExt;
    }

    // Сколько страниц у исходника — вне зависимости от того, какая открыта
    int pages = IsTiff(srcInfo.suffix()) ? CountPages(currentPath) : 1;

    if (pages > 1) {
        // Мульти-arg: оба значения подставляются за один проход
        QMessageBox box(this);
        box.setWindowTitle("Многостраничный TIFF");
        box.setText(QString("Файл содержит %1 страниц.\n\n"
                            "«Все страницы» — сохранить все (%2_01, %2_02, ...)\n"
                            "«Выбранные» — указать номера или диапазоны\n"
                            "«Только открытую» — сохранить текущую страницу")
                        .arg(QString::number(pages), fi.completeBaseName()));
        QPushButton* btnAll  = box.addButton("Все страницы", QMessageBox::YesRole);
        QPushButton* btnSel  = box.addButton("Выбранные...", QMessageBox::ActionRole);
        QPushButton* btnCur  = box.addButton("Только открытую", QMessageBox::NoRole);
        QPushButton* btnNone = box.addButton("Отмена", QMessageBox::RejectRole);
        box.setDefaultButton(btnAll);
        box.exec();

        if (box.clickedButton() == btnNone) {
            return;
        }

        QVector<int> pagesToSave; // 0-базированные, как у jumpToImage
        bool saveSelected = false;

        if (box.clickedButton() == btnAll) {
            pagesToSave.reserve(pages);
            for (int i = 0; i < pages; ++i) {
                pagesToSave.push_back(i);
            }
            saveSelected = true;
        } else if (box.clickedButton() == btnSel) {
            // Цикл ввода: невалидная спецификация возвращает к полю,
            // а не закрывает всё сохранение
            while (true) {
                bool ok = false;
                const QString spec = QInputDialog::getText(
                    this, "Выбор страниц",
                    QString("Всего страниц: %1\n"
                            "Номера и диапазоны через запятую, например: 1-3,7,10")
                        .arg(QString::number(pages)),
                    QLineEdit::Normal, "1", &ok);
                if (!ok) {
                    return; // отмена в поле ввода = отмена сохранения
                }
                pagesToSave = ParsePageSpec(spec, pages);
                if (!pagesToSave.isEmpty()) {
                    break;
                }
                QMessageBox::warning(this, "Ошибка",
                                     "Не удалось разобрать список страниц.\n"
                                     "Примеры: 2 или 1-5 или 2,5,9 или 1-3,7,10-12");
            }
            saveSelected = true;
        }

        if (saveSelected) {
            QString outputBase = fi.absolutePath() + "/" + fi.completeBaseName();

            QProgressDialog progress("Сохранение страниц...", "Отмена",
                                     0, pagesToSave.size(), this);
            progress.setWindowModality(Qt::WindowModal);
            progress.setObjectName("savePagesProgressDialog");
            // Имя для UI-автоматизации: QA будет обращаться к кнопке
            // по objectName, а не искать по тексту «Отмена»
            if (auto* cancelBtn = progress.findChild<QPushButton*>()) {
                cancelBtn->setObjectName("savePagesCancelButton");
            }

            bool canceled = false;
            int seq = 0; // позиция в списке выбранных — для шкалы прогресса
            SaveResult r = SaveImageFile(
                currentPath, outputBase, format, fileExt,
                [&](int page, int pageCount) -> bool {
                    progress.setLabelText(
                        QString("Сохранение: страница %1 из %2")
                            .arg(page + 1).arg(pageCount));
                    progress.setValue(seq++);
                    QCoreApplication::processEvents(); // не даём UI зависнуть
                    if (progress.wasCanceled()) {
                        canceled = true;
                        return false; // прервать сохранение
                    }
                    return true;
                },
                true /* перезапись: предупреждение уже было в диалоге сохранения */,
                pagesToSave);

            progress.setValue(progress.maximum());

            QString message = canceled
                                  ? QString("Отменено. Сохранено страниц: %1\nОшибок: %2")
                                        .arg(r.saved).arg(r.failed.size())
                                  : QString("Сохранено страниц: %1\nОшибок: %2")
                                        .arg(r.saved).arg(r.failed.size());

            if (r.failed.isEmpty() && !canceled) {
                QMessageBox::information(this, "Успешно", message);
            } else {
                if (!r.failed.isEmpty()) {
                    message += "\n\nНе удалось сохранить:\n" + r.failed.join("\n");
                }
                QMessageBox::warning(this, "Результат", message);
            }
            // Пейджер и превью сохраняем: пользователь может продолжить
            // работу со следующей записью
            return;
        }
        // «Только открытую» — сохранение продолжается старым кодом ниже
    }

    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    bool ok = FlattenAlpha(current_image_, format).save(path, format.toLatin1().constData());
    QGuiApplication::restoreOverrideCursor();

    if (!ok) {
        QMessageBox::warning(this, "Ошибка", "Не удалось сохранить изображение");
        return;
    }

    // Различимый результат: у многостраничного TIFF здесь сохранена
    // ровно одна страница из многих
    QString okMessage = (pages > 1)
                            ? "Изображение успешно сохранено (только открытая страница)\n" + path
                            : "Изображение успешно сохранено\n" + path;
    QMessageBox::information(this, "Успешно", okMessage);
    // Без ResetState: пейджер и превью остаются, можно сохранять следующий файл
}

// Сохранение всех открытых файлов в выбранную папку, в выбранный формат
void MainWindow::OnSaveAllClicked()
{
    if (entries_.isEmpty()) {
        QMessageBox::warning(this, "Ошибка", "Сначала откройте изображения");
        return;
    }

    QString outputDir = QFileDialog::getExistingDirectory(
        this, "Выбрать папку для сохранения");
    if (outputDir.isEmpty()) {
        return;
    }

    QString format = GetSelectedFormat();
    // Единообразно .jpeg на выходе (см. комментарий в OnSaveClicked)
    QString fileExt = (format == "JPEG") ? "jpeg" : format.toLower();

    // Уникальные исходники в порядке пейджера (записи страниц TIFF повторяются)
    QStringList sources;
    for (const PageEntry& e : std::as_const(entries_)) {
        if (!sources.contains(e.path)) {
            sources << e.path;
        }
    }

    // Пары «исходник → база имени результата». Одинаковые basename из разных
    // папок получают суффикс _2, _3..., чтобы не затирать друг друга
    struct Item { QString source; QString base; int pages; };
    QVector<Item> items;
    QHash<QString, int> baseCount;
    for (const QString& src : std::as_const(sources)) {
        QFileInfo info(src);
        QString base = info.completeBaseName();
        const int seen = ++baseCount[base];
        if (seen > 1) {
            base += "_" + QString::number(seen);
        }
        items.push_back({src, base, CountPages(src)});
    }

    // Один вопрос о перезаписи на весь запуск, а не молчаливая порча
    QStringList existing;
    for (const Item& it : std::as_const(items)) {
        int width = QString::number(it.pages).length();
        if (it.pages > 1) {
            for (int p = 0; p < it.pages; ++p) {
                QString name = QString("%1/%2_%3.%4").arg(outputDir, it.base)
                .arg(p + 1, width, 10, QLatin1Char('0')).arg(fileExt);
                if (QFileInfo::exists(name)) {
                    existing << name;
                }
            }
        } else {
            QString name = outputDir + "/" + it.base + "." + fileExt;
            if (QFileInfo::exists(name)) {
                existing << name;
            }
        }
    }

    bool overwrite = true;
    if (!existing.isEmpty()) {
        auto answer = QMessageBox::question(
            this, "Файлы уже существуют",
            QString("В выбранной папке уже есть %1 файлов с такими именами.\n"
                    "Перезаписать их?")
                .arg(QString::number(existing.size())),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::Yes);
        if (answer == QMessageBox::No) {
            return;
        }
        // Yes — overwrite остаётся true
    }

    // Общий прогресс по всем страницам всех файлов
    int totalPages = 0;
    for (const Item& it : std::as_const(items)) {
        totalPages += it.pages;
    }

    QProgressDialog progress("Сохранение...", "Отмена", 0, totalPages, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setObjectName("saveAllProgressDialog");
    if (auto* cancelBtn = progress.findChild<QPushButton*>()) {
        cancelBtn->setObjectName("saveAllCancelButton");
    }

    SaveResult totals;
    int currentPage = 0;
    bool canceled = false;

    for (const Item& it : std::as_const(items)) {
        if (progress.wasCanceled()) {
            canceled = true;
            break;
        }

        QFileInfo info(it.source);
        QString sourceSuffix = info.suffix().toLower();

        // Уже в целевом формате — пропуск. Сравниваем ТОЧНОЕ расширение:
        // jfif и jpg должны реально пересохраниться в .jpeg, иначе пользователь
        // не получит единообразных имён. Из пейджера файл не убираем —
        // просто двигаем шкалу прогресса
        bool sameFormat = (sourceSuffix == fileExt);
        if (sameFormat) {
            totals.skipped += it.pages;
            currentPage += it.pages;
            continue;
        }

        SaveResult r = SaveImageFile(
            it.source, outputDir + "/" + it.base, format, fileExt,
            [&](int page, int pageCount) -> bool {
                progress.setLabelText(
                    QString("Сохранение: %1 (страница %2 из %3)")
                        .arg(info.fileName()).arg(page + 1).arg(pageCount));
                progress.setValue(currentPage + page);
                QCoreApplication::processEvents();
                if (progress.wasCanceled()) {
                    canceled = true;
                    return false; // прервать сохранение
                }
                return true;
            },
            overwrite);

        currentPage += it.pages;
        totals.saved += r.saved;
        totals.skipped += r.skipped;
        totals.failed << r.failed;
    }

    progress.setValue(progress.maximum());

    QString message = QString("Сохранено: %1\nПропущено: %2\nОшибок: %3")
                          .arg(totals.saved)
                          .arg(totals.skipped)
                          .arg(totals.failed.size());

    if (canceled) {
        message = QString("Отменено. Сохранено: %1").arg(totals.saved) +
                  "\n" + message.mid(message.indexOf('\n') + 1);
    }

    if (!totals.failed.isEmpty()) {
        message += "\n\nНе удалось сохранить:\n" + totals.failed.join("\n");
    }

    QMessageBox::information(this, "Результат", message);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    // Принять drag, только если среди переносимых файлов есть картинка
    const QList<QUrl> urls = event->mimeData()->urls();
    for (const QUrl& url : urls) {
        QString suffix = QFileInfo(url.toLocalFile()).suffix().toLower();
        if (kImageExts.contains(suffix)) {
            event->acceptProposedAction();
            return;
        }
    }
}

void MainWindow::dropEvent(QDropEvent *event)
{
    // Собираем ВСЕ подходящие файлы — каждый станет элементом пейджера
    QStringList files;
    const QList<QUrl> urls = event->mimeData()->urls();
    for (const QUrl& url : urls) {
        QString filePath = url.toLocalFile();
        if (kImageExts.contains(QFileInfo(filePath).suffix().toLower())) {
            files << filePath;
        }
    }
    if (files.isEmpty()) {
        return;
    }

    BuildEntries(files);
    if (LoadEntry(0) && entries_.size() > 1) {
        QMessageBox::information(this, "Открыто",
                                 QString("Выбрано страниц: %1.\n"
                                         "Листайте кнопками ◀ ▶ или стрелками ← →.").arg(entries_.size()));
    }
}

// Удаление страниц многостраничного TIFF: пересборка в НОВЫЙ файл,
// оригинал не изменяется. Кодировка результата — LZW через GDI+:
// QImageWriter TIFF-страницы не дописывает (каждый write() пересоздаёт файл)
void MainWindow::OnDeletePages()
{
    const QString currentPath = CurrentPath();
    if (currentPath.isEmpty()) {
        QMessageBox::information(this, "Нет файла", "Сначала откройте файл TIFF.");
        return;
    }
    if (!IsTiff(QFileInfo(currentPath).suffix())) {
        QMessageBox::information(this, "Не TIFF",
                                 "Удаление страниц работает только с файлами TIFF.");
        return;
    }

    QImageReader reader(currentPath);
    const int total = reader.imageCount();
    if (total <= 1) {
        QMessageBox::information(this, "Не многостраничный",
                                 "В файле нет нескольких страниц — удалять нечего.");
        return;
    }

    // Цикл ввода: невалидная спецификация возвращает к полю,
    // «удалить все» — тоже, но с отдельным сообщением
    QVector<int> toDelete;
    while (true) {
        bool ok = false;
        const QString spec = QInputDialog::getText(
            this, "Удаление страниц",
            QString("Файл: %1\nВсего страниц: %2\n\n"
                    "Какие страницы удалить?\n"
                    "Номера и диапазоны через запятую, например: 2,5,9 или 1-3\n"
                    "(нумерация с 1, как в пейджере)")
                .arg(QFileInfo(currentPath).fileName()).arg(QString::number(total)),
            QLineEdit::Normal, QString(), &ok);
        if (!ok || spec.trimmed().isEmpty()) {
            return; // отмена в поле ввода = отмена операции
        }
        toDelete = ParsePageSpec(spec, total);
        if (toDelete.isEmpty()) {
            QMessageBox::warning(this, "Ошибка",
                                 "Не удалось разобрать список страниц.\n"
                                 "Примеры: 2 или 1-5 или 2,5,9 или 1-3,7,10-12");
            continue;
        }
        if (toDelete.size() >= total) {
            QMessageBox::information(this, "Все страницы",
                                     "Нельзя удалить все страницы — файл не может стать пустым.");
            continue;
        }
        break;
    }

    // Страницы к сохранению: все, кроме удаляемых, по возрастанию
    QVector<int> keepPages;
    keepPages.reserve(total - toDelete.size());
    for (int i = 0; i < total; ++i) {
        if (!toDelete.contains(i)) {
            keepPages.push_back(i);
        }
    }

    // Результат — в новый файл, предложенный пользователем
    const QFileInfo srcInfo(currentPath);
    QString outPath = QFileDialog::getSaveFileName(
        this, "Куда сохранить результат",
        srcInfo.absolutePath() + "/" + srcInfo.completeBaseName() + "_edited.tiff",
        "TIFF (*.tif *.tiff)");
    if (outPath.isEmpty()) {
        return;
    }
    // Нормализация расширения: пустое — дописать; чужое — заменить на tiff
    QFileInfo outInfo(outPath);
    const QString outExt = outInfo.suffix().toLower();
    if (outExt.isEmpty()) {
        outPath += ".tiff";
    } else if (!IsTiff(outExt)) {
        outPath.chop(outExt.length());
        outPath += "tiff";
    }
    if (QFileInfo::exists(outPath)) {
        if (QMessageBox::question(this, "Файл существует",
                                  QString("Перезаписать «%1»?").arg(QFileInfo(outPath).fileName()))
            != QMessageBox::Yes) {
            return;
        }
    }

    // Источники для писателя: все страницы к сохранению из текущего файла
    QVector<PageSource> sources;
    sources.reserve(keepPages.size());
    for (int p : keepPages) {
        sources.push_back({currentPath, p});
    }

    QProgressDialog progress("Пересборка TIFF...", "Отмена", 0, keepPages.size(), this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(400);
    progress.setObjectName("deletePagesProgressDialog");
    if (auto* cancelBtn = progress.findChild<QPushButton*>()) {
        cancelBtn->setObjectName("deletePagesCancelButton");
    }

    int seq = 0; // позиция в списке сохраняемых — для шкалы прогресса
    TiffSaveResult r;
    WriteTiffPages(sources, outPath,
                   [&](int step, int count) -> bool {
                       progress.setLabelText(
                           QString("Пересборка: страница %1 из %2").arg(step + 1).arg(count));
                       progress.setValue(seq++);
                       QCoreApplication::processEvents(); // не даём UI зависнуть
                       return !progress.wasCanceled();
                   },
                   &r);
    progress.setValue(progress.maximum());
    progress.close();

    if (r.canceled) {
        QMessageBox::warning(this, "Отменено",
                             QString("Сохранено страниц: %1 из %2.\n"
                                     "Частичный файл «%3» валиден, но в нём не все страницы.\n"
                                     "Оригинал не изменён.")
                                 .arg(r.saved).arg(keepPages.size()).arg(QFileInfo(outPath).fileName()));
        return;
    }
    if (r.failed == 0) {
        QMessageBox::information(this, "Готово",
                                 QString("Удалено страниц: %1. Осталось: %2.\nФайл: %3")
                                     .arg(toDelete.size()).arg(r.saved).arg(outPath));
    } else {
        QMessageBox::warning(this, "Готово с ошибками",
                             QString("Удалено страниц: %1. Осталось: %2. Ошибок: %3.")
                                 .arg(toDelete.size()).arg(r.saved).arg(r.failed));
    }
}

// Склейка нескольких файлов в один многостраничный TIFF.
// Порядок страниц = порядок выбора файлов; в каждом многостраничном
// файле пользователь выбирает страницы (все / список / пропустить)
void MainWindow::OnMergeTiff()
{
    const QStringList paths = QFileDialog::getOpenFileNames(
        this, "Выберите файлы для склейки (порядок выбора = порядок страниц)",
        CurrentPath().isEmpty() ? QString()
                                : QFileInfo(CurrentPath()).absolutePath(),
        kImageFilter);
    if (paths.isEmpty()) {
        return;
    }

    // Собираем список страниц. Отмена в любом диалоге файла — отмена
    // всей склейки, ничего не пишем
    QVector<PageSource> sources;
    sources.reserve(paths.size() * 4);

    for (const QString& p : paths) {
        const int pages = CountPages(p);

        if (pages <= 1) {
            // одностраничный файл — без вопросов, страницей целиком
            sources.push_back({p, 0});
            continue;
        }

        // Цикл на случай невалидной спецификации: возвращаемся к вводу
        while (true) {
            QMessageBox box(this);
            box.setWindowTitle("Многостраничный файл");
            box.setText(QString("Файл «%1» содержит %2 страниц.\n\n"
                                "«Все страницы» — добавить все\n"
                                "«Выбранные...» — указать номера или диапазоны\n"
                                "«Пропустить» — не включать этот файл")
                            .arg(QFileInfo(p).fileName(), QString::number(pages)));
            QPushButton* btnAll  = box.addButton("Все страницы", QMessageBox::YesRole);
            QPushButton* btnSel  = box.addButton("Выбранные...", QMessageBox::ActionRole);
            QPushButton* btnSkip = box.addButton("Пропустить", QMessageBox::NoRole);
            QPushButton* btnNone = box.addButton("Отмена", QMessageBox::RejectRole);
            box.setDefaultButton(btnAll);
            box.exec();

            if (box.clickedButton() == btnNone) {
                return; // отмена всей склейки
            }
            if (box.clickedButton() == btnAll) {
                for (int i = 0; i < pages; ++i) {
                    sources.push_back({p, i});
                }
                break;
            }
            if (box.clickedButton() == btnSkip) {
                break;
            }

            // «Выбранные...»
            bool ok = false;
            const QString spec = QInputDialog::getText(
                this, "Выбор страниц",
                QString("Файл: %1\nВсего страниц: %2\n\n"
                        "Номера и диапазоны через запятую, например: 1-3,7")
                    .arg(QFileInfo(p).fileName(), QString::number(pages)),
                QLineEdit::Normal, QString(), &ok);
            if (!ok) {
                return; // отмена в поле ввода = отмена склейки
            }
            const QVector<int> sel = ParsePageSpec(spec, pages);
            if (sel.isEmpty()) {
                QMessageBox::warning(this, "Ошибка",
                                     "Не удалось разобрать список страниц.\n"
                                     "Примеры: 2 или 1-5 или 2,5,9 или 1-3,7,10-12");
                continue; // снова диалог выбора действия
            }
            for (int i : sel) {
                sources.push_back({p, i});
            }
            break;
        }
    }

    if (sources.isEmpty()) {
        QMessageBox::information(this, "Нечего склеивать",
                                 "Ни одной страницы не выбрано.");
        return;
    }

    // Куда сохранить: предлагаю папку первого выбранного файла и имя _combined
    const QFileInfo firstInfo(sources.first().path);
    QString outPath = QFileDialog::getSaveFileName(
        this, "Куда сохранить результат",
        firstInfo.absolutePath() + "/" + firstInfo.completeBaseName() + "_combined.tiff",
        "TIFF (*.tif *.tiff)");
    if (outPath.isEmpty()) {
        return;
    }
    // Нормализация расширения: пустое — дописать; чужое — заменить на tiff
    QFileInfo outInfo(outPath);
    const QString outExt = outInfo.suffix().toLower();
    if (outExt.isEmpty()) {
        outPath += ".tiff";
    } else if (!IsTiff(outExt)) {
        outPath.chop(outExt.length());
        outPath += "tiff";
    }
    if (QFileInfo::exists(outPath)) {
        if (QMessageBox::question(this, "Файл существует",
                                  QString("Перезаписать «%1»?").arg(QFileInfo(outPath).fileName()))
            != QMessageBox::Yes) {
            return;
        }
    }

    QProgressDialog progress("Склейка...", "Отмена", 0, sources.size(), this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(400);
    progress.setObjectName("mergeProgressDialog");
    if (auto* cancelBtn = progress.findChild<QPushButton*>()) {
        cancelBtn->setObjectName("mergeCancelButton");
    }

    int seq = 0; // позиция в общем списке страниц — для шкалы прогресса
    TiffSaveResult r;
    WriteTiffPages(sources, outPath,
                   [&](int step, int count) -> bool {
                       progress.setLabelText(
                           QString("Склейка: страница %1 из %2").arg(step + 1).arg(count));
                       progress.setValue(seq++);
                       QCoreApplication::processEvents(); // не даём UI зависнуть
                       return !progress.wasCanceled();
                   },
                   &r);
    progress.setValue(progress.maximum());
    progress.close();

    if (r.canceled) {
        QMessageBox::warning(this, "Отменено",
                             QString("Записано страниц: %1 из %2.\n"
                                     "Частичный файл «%3» валиден, но в нём не все страницы.\n"
                                     "Исходные файлы не изменены.")
                                 .arg(r.saved).arg(sources.size())
                                 .arg(QFileInfo(outPath).fileName()));
        return;
    }
    if (r.failed == 0) {
        QMessageBox::information(this, "Готово",
                                 QString("Собран файл: %1\nСтраниц: %2")
                                     .arg(outPath).arg(r.saved));
    } else {
        QString msg = QString("Собрано страниц: %1. Ошибок: %2.\nФайл: %3")
                          .arg(r.saved).arg(r.failed).arg(outPath);
        if (!r.failedNames.isEmpty()) {
            msg += "\n\nНе удалось записать:\n" + r.failedNames.join("\n");
        }
        QMessageBox::warning(this, "Готово с ошибками", msg);
    }
}
