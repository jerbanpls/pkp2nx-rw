// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Windows Portable Devices (WPD), the part of Windows that talks MTP to a phone,
// a camera or a console. Everything on a device is an object with an ID, which is
// a text; files and folders are objects in a folder object, and a storage (the SD
// card) is the topmost folder.
#pragma once

#include <windows.h>
#include <portabledeviceapi.h>
// initguid.h: the names in portabledevice.h are defined here, not only declared.
// It comes after the interfaces, which bring the type of those names.
#include <initguid.h>
#include <portabledevice.h>
#include <wrl/client.h>

#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

// What the program ends with; scripts/card_winmtp.py knows NotThere.
enum class Exit { Done = 0, Failed = 1, NotThere = 3, NotAllowed = 4, NoDevice = 5 };

struct Failure : std::runtime_error {
    Failure(const std::string &what, Exit exit = Exit::Failed) : std::runtime_error(what), exit(exit) {}
    Exit exit;
};

std::string utf8(const std::wstring &text);

// A file, a folder or a storage.
struct Entry {
    std::wstring id, name;
    bool folder = false;
    bool ownFileName = false;       // the name is its file name, not a title
    std::optional<ULONGLONG> size;  // nothing: the device does not say
};

using Path = std::vector<std::wstring>;

// Calls off the upload that runs, from another thread; no other starts after it.
void stopTransfer();

class Device {
public:
    Device(const std::wstring &id, bool forWriting);
    ~Device();
    Device(const Device &) = delete;
    Device &operator=(const Device &) = delete;

    bool mayBeOnUsb();
    Entry storage(const std::wstring &id);
    void eachStorage(const std::function<void(const Entry &)> &see);

    // Calls `see` for every entry until it returns false.
    void each(const Entry &folder, const std::function<bool(const Entry &)> &see);
    std::optional<Entry> find(const Entry &folder, const std::wstring &name);
    std::optional<Entry> find(const Entry &from, const Path &path);

    Entry makeFolder(const Entry &parent, const std::wstring &name);
    void remove(const Entry &entry);
    void rename(const Entry &entry, const std::wstring &name);
    void download(const Entry &file, const std::wstring &local);
    // The bytes from `offset` on, `length` of them or all that follow.
    void upload(const std::wstring &local, ULONGLONG offset, std::optional<ULONGLONG> length,
                const Entry &parent, const std::wstring &name,
                const std::function<void(ULONGLONG)> &sent);

private:
    ComPtr<IPortableDeviceValues> ask(const std::wstring &id, std::initializer_list<PROPERTYKEY> what);
    ComPtr<IPortableDeviceValues> newObject(const Entry &parent, const std::wstring &name, const GUID &type);
    Entry entry(const std::wstring &id);

    ComPtr<IPortableDevice> m_device;
    ComPtr<IPortableDeviceContent> m_content;
    ComPtr<IPortableDeviceProperties> m_properties;
};

struct Found {
    std::wstring id, name;  // the name may be empty
};
std::vector<Found> portableDevices();
