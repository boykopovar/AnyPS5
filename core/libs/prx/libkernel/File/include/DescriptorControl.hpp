#ifndef CORE_LIBS_PRX_LIBKERNEL_FILE_DESCRIPTORCONTROL_HPP
#define CORE_LIBS_PRX_LIBKERNEL_FILE_DESCRIPTORCONTROL_HPP

#include <cstdint>
#include <exception>
#include <memory>
#include <vector>

namespace File {

class PipeSignal;

enum class FcntlArgument { None, Int, Pointer };

FcntlArgument FcntlArgumentOf(int command);
int Fcntl(int fd, int command, std::intptr_t argument);
bool IoctlRequestMalformed(std::uint64_t request);
bool CopyIoctlInput(std::uint64_t request, const void* argument, std::vector<unsigned char>& input);
int Ioctl(int fd, std::uint64_t request, void* argument);
int DuplicateFrom(int fd, int start);
void RememberDescriptor(int fd, int openFlags, bool fixedSizeWrites = false, bool readOnlyMount = false);
bool ReadOnlyMountDescriptor(int fd);
bool HasFixedSizeWrites(int fd);
void RememberPipe(int reader, int writer, int openFlags);
std::shared_ptr<PipeSignal> PipeSignalOf(int fd);
void ShareDescriptor(int from, int to);
void ForgetDescriptor(int fd);
int PipeProcessGroup(int fd);
int SetPipeProcessGroup(int fd, int group);
bool Appends(int fd);
bool SyncsWrites(int fd);
void SyncWrites(int fd);

class WriteSync {
public:
    explicit WriteSync(int fd) : _fd(fd), _syncs(SyncsWrites(fd)), _exceptions(std::uncaught_exceptions()) {}
    ~WriteSync() noexcept(false) {
        if (_syncs && std::uncaught_exceptions() == _exceptions) SyncWrites(_fd);
    }

private:
    int _fd;
    bool _syncs;
    int _exceptions;
};
bool IsVnode(int fd);
bool IsCharacterDevice(int fd);
bool GrantsAccess(int fd, bool write);

}

extern "C" bool DescriptorHasNoVnode_nid_no_patch(int fd);

#endif
