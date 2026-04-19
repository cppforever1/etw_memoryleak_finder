#pragma once

#include <Windows.h>

#include <memory>

template <typename T>
class UniqueOpaqueHandle
{
public:
    explicit UniqueOpaqueHandle(T handle = nullptr) noexcept
        : handle_(handle)
    {
    }

    UniqueOpaqueHandle(const UniqueOpaqueHandle &) = delete;
    UniqueOpaqueHandle &operator=(const UniqueOpaqueHandle &) = delete;

    UniqueOpaqueHandle(UniqueOpaqueHandle &&other) noexcept
        : handle_(other.release())
    {
    }

    UniqueOpaqueHandle &operator=(UniqueOpaqueHandle &&other) noexcept
    {
        if (this != &other)
        {
            reset(other.release());
        }
        return *this;
    }

    ~UniqueOpaqueHandle()
    {
        reset();
    }

    T get() const noexcept
    {
        return handle_;
    }

    explicit operator bool() const noexcept
    {
        return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE;
    }

    T release() noexcept
    {
        T tmp = handle_;
        handle_ = nullptr;
        return tmp;
    }

    void reset(T newHandle = nullptr) noexcept
    {
        if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE)
        {
            CloseHandle(handle_);
        }
        handle_ = newHandle;
    }

private:
    T handle_;
};

using UniqueWinHandle = UniqueOpaqueHandle<HANDLE>;
