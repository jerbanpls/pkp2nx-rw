// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "wpd.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <memory>
#include <mutex>

namespace {

struct Reason {
    Exit exit;
    const char *text;
};

// `opening`: the device itself is what may be missing, and a device ID from
// before the cable was pulled is an invalid argument to WPD.
Reason reasonOf(HRESULT hr, bool opening)
{
    static constexpr Reason noDevice = {Exit::NoDevice, "no MTP device (check the USB cable and console app)"};
    switch (hr) {
    case E_ACCESSDENIED:
    case STG_E_ACCESSDENIED:
    case HRESULT_FROM_WIN32(ERROR_WRITE_PROTECT):
        return {Exit::NotAllowed, "access denied"};
    case E_WPD_DEVICE_NOT_OPEN:
    case HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED):
    case HRESULT_FROM_WIN32(ERROR_NO_SUCH_DEVICE):
    case HRESULT_FROM_WIN32(ERROR_DEV_NOT_EXIST):
        return noDevice;
    case E_WPD_OBJECT_NOT_ATTACHED_TO_DEVICE:
    case HRESULT_FROM_WIN32(ERROR_NOT_FOUND):
    case HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND):
    case HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND):
        return opening ? noDevice : Reason{Exit::NotThere, "not found"};
    case E_INVALIDARG:
        if (opening)
            return noDevice;
        break;
    }
    return {Exit::Failed, nullptr};
}

// Every call to Windows goes through one of these two. `doing` completes the
// sentence "cannot ...".
void must(HRESULT hr, const char *doing, bool opening = false)
{
    if (SUCCEEDED(hr))
        return;
    const Reason reason = reasonOf(hr, opening);
    char code[24];
    std::snprintf(code, sizeof code, " (0x%08lX)", static_cast<unsigned long>(hr));
    throw Failure(std::string("cannot ") + doing + (reason.text ? ": " : "") +
                      (reason.text ? reason.text : "") + code, reason.exit);
}

void mustWin32(bool worked, const char *doing)
{
    if (!worked)
        must(HRESULT_FROM_WIN32(GetLastError()), doing);
}

template <class Class, class Interface>
ComPtr<Interface> make()
{
    ComPtr<Interface> made;
    // By __uuidof: MinGW's library lacks the CLSID_ and IID_ names of WPD.
    must(CoCreateInstance(__uuidof(Class), nullptr, CLSCTX_INPROC_SERVER, __uuidof(Interface),
                          reinterpret_cast<void **>(made.GetAddressOf())), "use Windows Portable Devices");
    return made;
}

ComPtr<IPortableDeviceValues> newValues()
{
    return make<PortableDeviceValues, IPortableDeviceValues>();
}

struct FreeText {
    void operator()(wchar_t *text) const { CoTaskMemFree(text); }
};
using Text = std::unique_ptr<wchar_t, FreeText>;

// A value that Windows fills in and that has to be cleared.
struct Variant : PROPVARIANT {
    Variant() { PropVariantInit(this); }
    ~Variant() { PropVariantClear(this); }
    Variant(const Variant &) = delete;
    Variant &operator=(const Variant &) = delete;
};

// A device that cannot give a property puts an error in its place. Returns that
// error, or `hr` when there is none.
HRESULT errorInPlace(IPortableDeviceValues *values, const PROPERTYKEY &key, HRESULT hr)
{
    HRESULT inside = S_OK;
    return SUCCEEDED(values->GetErrorValue(key, &inside)) && FAILED(inside) ? inside : hr;
}

// Empty when the object has none.
std::wstring textOf(IPortableDeviceValues *values, const PROPERTYKEY &key)
{
    LPWSTR raw = nullptr;
    const HRESULT hr = values->GetStringValue(key, &raw);
    const Text text(raw);
    if (SUCCEEDED(hr))
        return text ? text.get() : L"";
    // Without the right to read a name, the file must not pass for a missing one.
    const HRESULT why = errorInPlace(values, key, hr);
    if (reasonOf(why, false).exit == Exit::NotAllowed)
        must(why, "read a name on the device");
    return {};
}

class LocalFile {
public:
    LocalFile(const std::wstring &path, DWORD access, DWORD creation)
        : m_file(CreateFileW(path.c_str(), access, access == GENERIC_READ ? FILE_SHARE_READ : 0, nullptr,
                             creation, FILE_ATTRIBUTE_NORMAL, nullptr))
    {
        mustWin32(m_file != INVALID_HANDLE_VALUE, "open the file on this computer");
    }
    ~LocalFile() { CloseHandle(m_file); }
    LocalFile(const LocalFile &) = delete;
    LocalFile &operator=(const LocalFile &) = delete;

    ULONGLONG size() const
    {
        LARGE_INTEGER size;
        mustWin32(GetFileSizeEx(m_file, &size), "read the size of the file on this computer");
        return size.QuadPart;
    }
    void seek(ULONGLONG offset)
    {
        LARGE_INTEGER to;
        to.QuadPart = offset;
        mustWin32(SetFilePointerEx(m_file, to, nullptr, FILE_BEGIN), "read the file on this computer");
    }
    DWORD read(BYTE *to, DWORD most)
    {
        DWORD got = 0;
        mustWin32(ReadFile(m_file, to, most, &got, nullptr), "read the file on this computer");
        return got;
    }
    void write(const BYTE *from, DWORD count)
    {
        DWORD written = 0;
        mustWin32(WriteFile(m_file, from, count, &written, nullptr), "write the file on this computer");
        if (written != count)
            throw Failure("the file on this computer took only a part of the data");
    }

private:
    HANDLE m_file;
};

// WPD says what size its driver likes best; 0 if it does not know.
std::vector<BYTE> bufferFor(DWORD liked)
{
    constexpr DWORD KiB = 1024;
    return std::vector<BYTE>(liked ? std::min(liked, 4096 * KiB) : 64 * KiB);
}

// The transfer that runs, for stopTransfer() on another thread.
std::atomic<bool> g_stopping{false};
std::mutex g_streamLock;
IPortableDeviceDataStream *g_stream = nullptr;

struct Cancellable {
    explicit Cancellable(const ComPtr<IStream> &stream)
    {
        // Not every driver has it. The loop over the data stops all the same.
        if (FAILED(stream.Get()->QueryInterface(__uuidof(IPortableDeviceDataStream),
                                                reinterpret_cast<void **>(m_stream.GetAddressOf()))))
            return;
        const std::lock_guard<std::mutex> lock(g_streamLock);
        g_stream = m_stream.Get();
    }
    ~Cancellable()
    {
        const std::lock_guard<std::mutex> lock(g_streamLock);
        g_stream = nullptr;
    }
    Cancellable(const Cancellable &) = delete;
    Cancellable &operator=(const Cancellable &) = delete;

private:
    ComPtr<IPortableDeviceDataStream> m_stream;
};

} // namespace

void stopTransfer()
{
    g_stopping = true;
    const std::lock_guard<std::mutex> lock(g_streamLock);
    if (g_stream)
        g_stream->Cancel();
}

std::string utf8(const std::wstring &text)
{
    const auto convert = [&text](char *to, int room) {
        return WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), to, room,
                                   nullptr, nullptr);
    };
    std::string bytes(text.empty() ? 0 : convert(nullptr, 0), '\0');
    if (!text.empty())
        mustWin32(!bytes.empty() && convert(bytes.data(), static_cast<int>(bytes.size())), "convert text");
    return bytes;
}

std::vector<Found> portableDevices()
{
    const auto manager = make<PortableDeviceManager, IPortableDeviceManager>();
    DWORD count = 0;
    must(manager->GetDevices(nullptr, &count), "list the devices");
    std::vector<LPWSTR> ids(count);
    if (count)
        must(manager->GetDevices(ids.data(), &count), "list the devices");

    std::vector<Found> devices;
    for (LPWSTR raw : ids) {
        const Text id(raw);
        if (!id)
            continue;  // pulled out between the two calls
        std::wstring name;
        DWORD room = 0;
        if (SUCCEEDED(manager->GetDeviceFriendlyName(id.get(), nullptr, &room)) && room) {
            name.resize(room);
            if (FAILED(manager->GetDeviceFriendlyName(id.get(), name.data(), &room)))
                name.clear();
            name.resize(wcslen(name.c_str()));
        }
        devices.push_back({id.get(), name});
    }
    return devices;
}

Device::Device(const std::wstring &id, bool forWriting)
    : m_device(make<PortableDeviceFTM, IPortableDevice>())
{
    const auto us = newValues();
    const DWORD access = forWriting ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ;
    must(us->SetStringValue(WPD_CLIENT_NAME, L"PKP2NX"), "introduce the app");
    must(us->SetUnsignedIntegerValue(WPD_CLIENT_DESIRED_ACCESS, access), "introduce the app");
    // The driver runs as another user and needs to act as this one.
    must(us->SetUnsignedIntegerValue(WPD_CLIENT_SECURITY_QUALITY_OF_SERVICE, SECURITY_IMPERSONATION),
         "introduce the app");
    must(m_device->Open(id.c_str(), us.Get()), "open the device", true);
    must(m_device->Content(&m_content), "open the device's files");
    must(m_content->Properties(&m_properties), "open the device's files");
}

Device::~Device()
{
    m_device->Close();
}

ComPtr<IPortableDeviceValues> Device::ask(const std::wstring &id, std::initializer_list<PROPERTYKEY> what)
{
    const auto keys = make<PortableDeviceKeyCollection, IPortableDeviceKeyCollection>();
    for (const PROPERTYKEY &key : what)
        must(keys->Add(key), "ask the device");
    ComPtr<IPortableDeviceValues> values;
    must(m_properties->GetValues(id.c_str(), keys.Get(), &values), "read from the device");
    return values;
}

bool Device::mayBeOnUsb()
{
    ULONG way = WPD_DEVICE_TRANSPORT_UNSPECIFIED;
    // Not every driver answers this. Such a device stays on the list, and whether
    // it has a storage decides.
    if (FAILED(ask(WPD_DEVICE_OBJECT_ID, {WPD_DEVICE_TRANSPORT})
                   ->GetUnsignedIntegerValue(WPD_DEVICE_TRANSPORT, &way)))
        return true;
    return way == WPD_DEVICE_TRANSPORT_UNSPECIFIED || way == WPD_DEVICE_TRANSPORT_USB;
}

void Device::eachStorage(const std::function<void(const Entry &)> &see)
{
    ComPtr<IPortableDeviceCapabilities> abilities;
    ComPtr<IPortableDevicePropVariantCollection> list;
    DWORD count = 0;
    must(m_device->Capabilities(&abilities), "list the storages");
    must(abilities->GetFunctionalObjects(WPD_FUNCTIONAL_CATEGORY_STORAGE, &list), "list the storages");
    must(list->GetCount(&count), "list the storages");
    // One by one: a storage that cannot be read must not hide those before it.
    for (DWORD i = 0; i < count; i++) {
        Variant id;
        must(list->GetAt(i, &id), "list the storages");
        if (id.vt != VT_LPWSTR || !id.pwszVal)
            throw Failure("the device names a storage without an ID");
        see(storage(id.pwszVal));
    }
}

Entry Device::storage(const std::wstring &id)
{
    const auto values = ask(id, {WPD_FUNCTIONAL_OBJECT_CATEGORY, WPD_OBJECT_NAME});
    GUID category;
    if (FAILED(values->GetGuidValue(WPD_FUNCTIONAL_OBJECT_CATEGORY, &category)) ||
        !IsEqualGUID(category, WPD_FUNCTIONAL_CATEGORY_STORAGE))
        throw Failure("the device has no storage " + utf8(id), Exit::NotThere);
    Entry storage;
    storage.id = id;
    storage.name = textOf(values.Get(), WPD_OBJECT_NAME);
    storage.folder = true;
    return storage;
}

Entry Device::entry(const std::wstring &id)
{
    const auto values = ask(id, {WPD_OBJECT_CONTENT_TYPE, WPD_OBJECT_ORIGINAL_FILE_NAME, WPD_OBJECT_NAME,
                                 WPD_OBJECT_SIZE});
    Entry entry;
    entry.id = id;

    GUID type;
    const HRESULT hr = values->GetGuidValue(WPD_OBJECT_CONTENT_TYPE, &type);
    if (FAILED(hr))
        must(errorInPlace(values.Get(), WPD_OBJECT_CONTENT_TYPE, hr), "tell files from folders");
    entry.folder = IsEqualGUID(type, WPD_CONTENT_TYPE_FOLDER);

    entry.name = textOf(values.Get(), WPD_OBJECT_ORIGINAL_FILE_NAME);
    entry.ownFileName = !entry.name.empty();
    if (!entry.ownFileName)
        entry.name = textOf(values.Get(), WPD_OBJECT_NAME);

    ULONGLONG size;
    if (SUCCEEDED(values->GetUnsignedLargeIntegerValue(WPD_OBJECT_SIZE, &size)))
        entry.size = size;
    return entry;
}

void Device::each(const Entry &folder, const std::function<bool(const Entry &)> &see)
{
    ComPtr<IEnumPortableDeviceObjectIDs> ids;
    must(m_content->EnumObjects(0, folder.id.c_str(), nullptr, &ids), "list a folder");
    for (bool more = true; more;) {
        // One at a time: whoever looks for a name stops at it, and to describe an
        // entry is what takes long.
        LPWSTR raw = nullptr;
        ULONG got = 0;
        const HRESULT hr = ids->Next(1, &raw, &got);
        const Text id(raw);
        must(hr, "list a folder");
        more = got && id && see(entry(id.get()));
    }
}

std::optional<Entry> Device::find(const Entry &folder, const std::wstring &name)
{
    std::optional<Entry> found;
    if (!folder.folder)
        return found;
    each(folder, [&](const Entry &entry) {
        // The card's file system does not tell capital letters apart.
        if (CompareStringOrdinal(entry.name.c_str(), -1, name.c_str(), -1, TRUE) == CSTR_EQUAL)
            found = entry;
        return !found;
    });
    return found;
}

std::optional<Entry> Device::find(const Entry &from, const Path &path)
{
    std::optional<Entry> at = from;
    for (auto name = path.begin(); at && name != path.end(); ++name)
        at = find(Entry(*at), *name);
    return at;
}

ComPtr<IPortableDeviceValues> Device::newObject(const Entry &parent, const std::wstring &name, const GUID &type)
{
    const auto values = newValues();
    must(values->SetStringValue(WPD_OBJECT_PARENT_ID, parent.id.c_str()), "describe the new entry");
    must(values->SetGuidValue(WPD_OBJECT_CONTENT_TYPE, type), "describe the new entry");
    // The title and the file name: drivers differ in which of them they take.
    must(values->SetStringValue(WPD_OBJECT_NAME, name.c_str()), "describe the new entry");
    must(values->SetStringValue(WPD_OBJECT_ORIGINAL_FILE_NAME, name.c_str()), "describe the new entry");
    return values;
}

Entry Device::makeFolder(const Entry &parent, const std::wstring &name)
{
    const auto values = newObject(parent, name, WPD_CONTENT_TYPE_FOLDER);
    LPWSTR raw = nullptr;
    const HRESULT hr = m_content->CreateObjectWithPropertiesOnly(values.Get(), &raw);
    const Text id(raw);
    must(hr, "make a folder on the device");
    if (!id)
        throw Failure("the device made a folder without an ID");
    Entry made;
    made.id = id.get();
    made.name = name;
    made.folder = made.ownFileName = true;
    return made;
}

void Device::remove(const Entry &entry)
{
    const auto ids = make<PortableDevicePropVariantCollection, IPortableDevicePropVariantCollection>();
    std::wstring id = entry.id;
    PROPVARIANT value;  // not a Variant: the text stays ours, Add copies it
    PropVariantInit(&value);
    value.vt = VT_LPWSTR;
    value.pwszVal = id.data();
    must(ids->Add(&value), "delete on the device");

    ComPtr<IPortableDevicePropVariantCollection> results;
    must(m_content->Delete(PORTABLE_DEVICE_DELETE_NO_RECURSION, ids.Get(), &results), "delete on the device");
    // The call has worked even if nothing was deleted; the results say.
    Variant result;
    if (results)
        must(results->GetAt(0, &result), "delete on the device");
    if (result.vt != VT_ERROR)
        throw Failure("the device does not say whether it deleted " + utf8(entry.name));
    must(result.scode, "delete on the device");
}

void Device::rename(const Entry &entry, const std::wstring &name)
{
    const PROPERTYKEY key = entry.ownFileName ? WPD_OBJECT_ORIGINAL_FILE_NAME : WPD_OBJECT_NAME;
    const auto values = newValues();
    must(values->SetStringValue(key, name.c_str()), "rename on the device");
    ComPtr<IPortableDeviceValues> results;
    const HRESULT hr = m_properties->SetValues(entry.id.c_str(), values.Get(), &results);
    must(hr, "rename on the device");
    HRESULT result = S_OK;
    if (results && SUCCEEDED(results->GetErrorValue(key, &result)))
        must(result, "rename on the device");
    else if (hr != S_OK)  // S_FALSE: something was not set, and nothing says what
        throw Failure("the device does not say whether it renamed " + utf8(entry.name));
}

void Device::download(const Entry &file, const std::wstring &local)
{
    ComPtr<IPortableDeviceResources> resources;
    ComPtr<IStream> stream;
    DWORD liked = 0;
    must(m_content->Transfer(&resources), "open the file on the device");
    must(resources->GetStream(file.id.c_str(), WPD_RESOURCE_DEFAULT, STGM_READ, &liked, &stream),
         "open the file on the device");
    std::vector<BYTE> buffer = bufferFor(liked);

    // Under another name until it is complete: the file it replaces may be the
    // only good copy.
    const std::wstring part = local + L".pkp2nx-" + std::to_wstring(GetCurrentProcessId());
    ULONGLONG total = 0;
    auto out = std::make_unique<LocalFile>(part, GENERIC_WRITE, CREATE_NEW);
    try {
        for (ULONG got = 1; got; total += got) {
            got = 0;
            must(stream->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &got),
                 "read the file on the device");
            if (got)
                out->write(buffer.data(), got);
        }
        if (file.size && *file.size != total)
            throw Failure("the device sent " + std::to_string(total) + " bytes of a file with " +
                          std::to_string(*file.size));
        out.reset();
        mustWin32(MoveFileExW(part.c_str(), local.c_str(), MOVEFILE_REPLACE_EXISTING),
                  "save the file on this computer");
    } catch (...) {
        out.reset();
        DeleteFileW(part.c_str());
        throw;
    }
}

void Device::upload(const std::wstring &local, ULONGLONG offset, std::optional<ULONGLONG> length,
                    const Entry &parent, const std::wstring &name,
                    const std::function<void(ULONGLONG)> &sent)
{
    LocalFile in(local, GENERIC_READ, OPEN_EXISTING);
    const ULONGLONG size = in.size();
    if (offset > size || length.value_or(0) > size - offset)
        throw Failure("the file on this computer is shorter than the part to send");
    in.seek(offset);
    ULONGLONG left = length.value_or(size - offset);
    if (find(parent, name))
        throw Failure("the device already has " + utf8(name));

    const auto values = newObject(parent, name, WPD_CONTENT_TYPE_GENERIC_FILE);
    must(values->SetGuidValue(WPD_OBJECT_FORMAT, WPD_OBJECT_FORMAT_UNSPECIFIED), "describe the new entry");
    // MTP tells the size before the data.
    must(values->SetUnsignedLargeIntegerValue(WPD_OBJECT_SIZE, left), "describe the new entry");
    ComPtr<IStream> stream;
    DWORD liked = 0;
    must(m_content->CreateObjectWithPropertiesAndData(values.Get(), &stream, &liked, nullptr),
         "make a file on the device");
    std::vector<BYTE> buffer = bufferFor(liked);
    const ULONGLONG whole = left;
    const Cancellable now(stream);
    try {
        while (left) {
            if (g_stopping)
                throw Failure("stopped");
            const DWORD got = in.read(buffer.data(), static_cast<DWORD>(std::min<ULONGLONG>(left, buffer.size())));
            if (!got)
                throw Failure("the file on this computer became shorter while it was sent");
            left -= got;
            for (ULONG done = 0, taken; done < got; done += taken) {
                taken = 0;
                must(stream->Write(buffer.data() + done, got - done, &taken), "write the file on the device");
                if (!taken)
                    throw Failure("the device takes no more data");
            }
            sent(whole - left);
        }
        // Only now does the file exist, an empty one too.
        must(stream->Commit(STGC_DEFAULT), "finish the file on the device");
    } catch (...) {
        stream->Revert();
        throw;
    }
}
