#ifndef RELINKER_PARSING_ELFREADER_HPP
#define RELINKER_PARSING_ELFREADER_HPP

#include <relinker/domain/IElfReader.hpp>
#include <vector>

namespace Relinker {

class ElfReader : public IElfReader {
public:
    explicit ElfReader(std::vector<std::uint8_t> fileBuffer);

    void ValidateMagic() const;
    ElfHeader ReadHeader() const override;
    std::vector<ProgramHeader> ReadProgramHeaders() const override;
    std::vector<SectionHeader> ReadSectionHeaders() const override;
    std::uint64_t ReadDynamicSymbolCount(FileByteOffset symbolOffset, std::uint32_t minimum) const override;
    std::vector<DynamicTag> ReadDynamicTags(const ProgramHeader& dynamicHeader) const override;
    FileByteOffset TranslateVirtualAddress(VirtualAddress address) const override;
    std::vector<std::uint8_t> ReadSegment(const ProgramHeader& header) const override;
    std::uint64_t GetFileSize() const override;
    const std::vector<std::uint8_t>& GetRawBytes() const override;
    std::vector<std::uint8_t> TakeBytes();

private:
    std::vector<std::uint8_t> _fileBuffer;

    std::uint64_t _readU64At(FileByteOffset offset) const;
    std::uint32_t _readU32At(FileByteOffset offset) const;
    std::uint16_t _readU16At(FileByteOffset offset) const;
    std::uint8_t _readU8At(FileByteOffset offset) const;
    std::vector<SectionHeader> _readSectionHeaders(bool resolveNames) const;
    std::string _resolveShdrName(std::uint32_t nameOffset, const ElfHeader& header, std::uint64_t stringIndex) const;
    std::string formatMagic() const;
};

}

#endif
