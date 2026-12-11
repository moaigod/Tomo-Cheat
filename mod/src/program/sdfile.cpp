#include "sdfile.hpp"
#include "lib.hpp"

// Declared here directly (signatures match the SDK's exports).
namespace nn::fs {
    struct FileHandle { void *handle; };
    struct WriteOption { int flags; };
    Result MountSdCard(char const *mount);
    Result MountSdCardForDebug(char const *mount);
    Result CreateDirectory(char const *path);
    Result CreateFile(char const *path, long size);
    Result DeleteFile(char const *path);
    Result OpenFile(FileHandle *out, char const *path, int mode);
    void   CloseFile(FileHandle handle);
    Result GetFileSize(long *size, FileHandle handle);
    Result ReadFile(unsigned long *bytesRead, FileHandle handle, long pos, void *buf, unsigned long size);
    Result WriteFile(FileHandle handle, long pos, void const *buf, unsigned long size, WriteOption const &opt);
}

namespace sd {
    namespace {
        int sState = 0;          // 0 untried, 1 ok, -1 failed
        volatile int sLock = 0;

        struct Guard {
            Guard() { while (__atomic_exchange_n(&sLock, 1, __ATOMIC_ACQUIRE)) {} }
            ~Guard() { __atomic_store_n(&sLock, 0, __ATOMIC_RELEASE); }
        };

        constexpr int kRead = 1, kWrite = 2, kAppend = 4;
    }

    bool Ready() {
        if (sState == 0) {
            Guard g;
            if (sState == 0) {
                bool ok = R_SUCCEEDED(nn::fs::MountSdCard("sd")) || R_SUCCEEDED(nn::fs::MountSdCardForDebug("sd"));
                if (ok) nn::fs::CreateDirectory(kDir);   // fails harmlessly if it exists
                sState = ok ? 1 : -1;
            }
        }
        return sState == 1;
    }

    bool WriteWhole(const char *path, const void *data, size_t size) {
        if (!Ready()) return false;
        Guard g;
        nn::fs::DeleteFile(path);
        if (R_FAILED(nn::fs::CreateFile(path, (long) size))) return false;
        nn::fs::FileHandle h{};
        if (R_FAILED(nn::fs::OpenFile(&h, path, kWrite))) return false;
        bool ok = R_SUCCEEDED(nn::fs::WriteFile(h, 0, data, size, {1}));
        nn::fs::CloseFile(h);
        return ok;
    }

    bool Append(const char *path, const void *data, size_t size) {
        if (!Ready()) return false;
        Guard g;
        nn::fs::FileHandle h{};
        if (R_FAILED(nn::fs::OpenFile(&h, path, kWrite | kAppend))) {
            if (R_FAILED(nn::fs::CreateFile(path, 0))) return false;
            if (R_FAILED(nn::fs::OpenFile(&h, path, kWrite | kAppend))) return false;
        }
        long pos = 0;
        nn::fs::GetFileSize(&pos, h);
        bool ok = R_SUCCEEDED(nn::fs::WriteFile(h, pos, data, size, {1}));
        nn::fs::CloseFile(h);
        return ok;
    }

    long ReadWhole(const char *path, void *buf, size_t max) {
        if (!Ready()) return -1;
        Guard g;
        nn::fs::FileHandle h{};
        if (R_FAILED(nn::fs::OpenFile(&h, path, kRead))) return -1;
        unsigned long got = 0;
        Result r = nn::fs::ReadFile(&got, h, 0, buf, max);
        nn::fs::CloseFile(h);
        return R_SUCCEEDED(r) ? (long) got : -1;
    }
}
