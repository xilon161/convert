#ifndef VERSION_H
#define VERSION_H

// Единственная точка правды: строка с номером версии.
// Используется и в ресурсах (.rc), и в заголовке окна.
// 0.5.0 — две фичи: удаление страниц TIFF и склейка в TIFF.
// Суффикс -beta сохраняем до проверки 0.5.0 на живых файлах
#define APP_VERSION_STR             "0.5.0-beta"

#define VER_FILEVERSION             0,5,0,0
#define VER_FILEVERSION_STR         "0.5.0.0\0"
#define VER_PRODUCTVERSION          0,5,0,0
#define VER_PRODUCTVERSION_STR      "0.5.0-beta\0"

#define VER_COMPANYNAME_STR         "xilon"
#define VER_FILEDESCRIPTION_STR     "Image Converter"
#define VER_INTERNALNAME_STR        "Convert"
#define VER_LEGALCOPYRIGHT_STR      "Copyright (C) 2026 xilon"
#define VER_ORIGINALFILENAME_STR    "Convert.exe"
#define VER_PRODUCTNAME_STR         "Convert"

#endif // VERSION_H
