#pragma once
#include <cstdint>

namespace Icu::NumberFormatBackend {

struct ParseErrorData {
    std::int32_t line;
    std::int32_t offset;
    char16_t preContext[16];
    char16_t postContext[16];
};

struct FieldPositionData {
    std::int32_t field;
    std::int32_t beginIndex;
    std::int32_t endIndex;
};

void* Open(std::int32_t style, const char16_t* pattern, std::int32_t patternLength, const char* locale,
           ParseErrorData* parseError, std::int32_t* status);
void Close(void* fmt);
void* Clone(const void* fmt, std::int32_t* status);
std::int32_t FormatDouble(const void* fmt, double number, char16_t* result, std::int32_t resultLength,
                          FieldPositionData* position, std::int32_t* status);
std::int32_t FormatDoubleForFields(const void* fmt, double number, char16_t* result, std::int32_t resultLength,
                                   void* fpositer, std::int32_t* status);
std::int32_t FormatDecimal(const void* fmt, const char* number, std::int32_t length, char16_t* result,
                           std::int32_t resultLength, FieldPositionData* position, std::int32_t* status);
std::int32_t GetSymbol(const void* fmt, std::int32_t symbol, char16_t* buffer, std::int32_t size,
                       std::int32_t* status);
std::int32_t GetTextAttribute(const void* fmt, std::int32_t tag, char16_t* result, std::int32_t resultLength,
                              std::int32_t* status);
void SetAttribute(void* fmt, std::int32_t attr, std::int32_t newValue);
void SetTextAttribute(void* fmt, std::int32_t tag, const char16_t* newValue, std::int32_t newValueLength,
                      std::int32_t* status);

}
