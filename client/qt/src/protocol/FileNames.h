#pragma once

#include <QString>

// safeDownloadFileName 生成不含路径和非法字符的本地保存名，保留原扩展名并避开 Windows 保留设备名。
QString safeDownloadFileName(const QString &serverFileName, const QString &attachmentId);

// uniqueDownloadPath 在目标目录遇到同名文件时追加 (1)、(2)，不覆盖已有文件。
QString uniqueDownloadPath(const QString &directory, const QString &fileName);
