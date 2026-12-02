#pragma once

#include "CoreMinimal.h"
#include "Snapshot/FBPGraphSnapshot.h"

class BPREADEREDITOR_API FBPReportWriter
{
public:
    // JSON — индексный формат (см. комментарий в .cpp). Один файл на ассет
    // в обоих режимах экспорта.
    static bool WriteToJson(const FBPReaderSnapshot& Snapshot, const FString& OutputFilePath);

    // "Entire file": один .md со всем содержимым.
    static bool WriteToMarkdown(const FBPReaderSnapshot& Snapshot, const FString& OutputFilePath);

    // "As parts": IndexFilePath — путь к индекс-файлу (<AssetName>.md).
    // Полные пины/связи каждого графа пишутся в подпапку <AssetName>/ рядом
    // с индексом. Возвращает true, если индекс и хотя бы один графовый файл
    // записаны успешно.
    static bool WriteToMarkdownSplit(const FBPReaderSnapshot& Snapshot, const FString& IndexFilePath);
};