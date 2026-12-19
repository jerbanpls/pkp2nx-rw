// SPDX-License-Identifier: MIT
// stdout carries UTF-8 JSON lines for queries, and stderr carries diagnostics.
#include <windows.h>
#include <portabledeviceapi.h>
#include <initguid.h>
#include <portabledevice.h>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
constexpr int not_found = 3;
constexpr int access_denied = 4;
constexpr int no_device = 5;

struct Error : std::runtime_error {
    int status;
    explicit Error(const std::string& message, int code = 1)
        : std::runtime_error(message), status(code) {}
};

bool missing(HRESULT hr)
{
    return hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND) ||
           hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ||
           hr == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND) ||
           hr == E_WPD_OBJECT_NOT_ATTACHED_TO_DEVICE;
}

void check(HRESULT hr, const char* action, bool opening = false)
{
    if (SUCCEEDED(hr)) {
        return;
    }
    int code = 1;
    const char* reason = "";
    if (hr == E_ACCESSDENIED || hr == STG_E_ACCESSDENIED ||
        hr == HRESULT_FROM_WIN32(ERROR_WRITE_PROTECT)) {
        code = access_denied;
        reason = ": access denied";
    } else if ((opening && (missing(hr) || hr == E_INVALIDARG)) || hr == E_WPD_DEVICE_NOT_OPEN ||
               hr == HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED) ||
               hr == HRESULT_FROM_WIN32(ERROR_NO_SUCH_DEVICE) ||
               hr == HRESULT_FROM_WIN32(ERROR_DEV_NOT_EXIST)) {
        code = no_device;
        reason = ": no MTP device (check the USB cable and console app)";
    } else if (missing(hr)) {
        code = not_found;
        reason = ": not found";
    }
    char hex[16];
    std::snprintf(hex, sizeof(hex), " (0x%08lX)", static_cast<unsigned long>(hr));
    throw Error(std::string(action) + reason + hex, code);
}

void check_win32(BOOL ok, const char* action)
{
    if (!ok) {
        check(HRESULT_FROM_WIN32(GetLastError()), action);
    }
}

struct Apartment {
    Apartment() { check(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "initialize WPD COM"); }
    ~Apartment() { CoUninitialize(); }
};

template<class T>
class Com {
    T* ptr = nullptr;

public:
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    Com(Com&& other) noexcept : ptr(other.ptr) { other.ptr = nullptr; }
    ~Com() { if (ptr) ptr->Release(); }
    T** out() { return &ptr; } // For an empty Com.
    T* operator->() const { return ptr; }
    T* get() const { return ptr; }
};

template<class Class, class Interface>
Com<Interface> create(const char* action)
{
    Com<Interface> result;
    // MinGW's portabledeviceguids archive omits these CLSIDs and IIDs.
    check(CoCreateInstance(__uuidof(Class), nullptr, CLSCTX_INPROC_SERVER,
                           IID_PPV_ARGS(result.out())), action);
    return result;
}

struct FreeTaskMemory {
    void operator()(wchar_t* ptr) const { CoTaskMemFree(ptr); }
};
using TaskString = std::unique_ptr<wchar_t, FreeTaskMemory>;

struct Variant {
    PROPVARIANT value{};
    ~Variant() { PropVariantClear(&value); }
};

std::string utf8(std::wstring_view wide)
{
    if (wide.empty()) {
        return {};
    }
    const int size = static_cast<int>(wide.size());
    const int count = WideCharToMultiByte(CP_UTF8, 0, wide.data(), size, nullptr, 0,
                                          nullptr, nullptr);
    check_win32(count != 0, "encode UTF-8");
    std::string result(count, '\0');
    check_win32(WideCharToMultiByte(CP_UTF8, 0, wide.data(), size, result.data(), count,
                                   nullptr, nullptr) != 0, "encode UTF-8");
    return result;
}

std::string json(std::wstring_view wide)
{
    std::string out = "\"";
    constexpr char hex[] = "0123456789abcdef";
    for (unsigned char c : utf8(wide)) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c < 32) {
            out += "\\u00";
            out += hex[c >> 4];
            out += hex[c & 15];
        } else {
            out += static_cast<char>(c);
        }
    }
    return out + '"';
}

const char* boolean(bool value) { return value ? "true" : "false"; }

bool same_name(const std::wstring& a, const std::wstring& b)
{
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

void validate_name(const std::wstring& name)
{
    if (name.empty() || name == L"." || name == L".." ||
        name.find_first_of(L"/\\") != std::wstring::npos) {
        throw Error("invalid MTP object name: " + utf8(name));
    }
}

std::vector<std::wstring> components(std::wstring_view path)
{
    if (!path.empty() && path.front() == L'/') {
        path.remove_prefix(1);
    }
    std::vector<std::wstring> parts;
    while (!path.empty()) {
        auto end = path.find(L'/');
        parts.emplace_back(path.substr(0, end));
        validate_name(parts.back());
        if (end == path.npos) {
            break;
        }
        path.remove_prefix(end + 1);
    }
    return parts;
}

Com<IPortableDeviceValues> values()
{
    return create<PortableDeviceValues, IPortableDeviceValues>("create WPD property set");
}

std::wstring string_property(IPortableDeviceValues* props, const PROPERTYKEY& key)
{
    LPWSTR raw = nullptr;
    HRESULT hr = props->GetStringValue(key, &raw);
    TaskString value(raw);
    // Optional properties can be missing or reported as VT_ERROR.
    if (FAILED(hr)) {
        HRESULT error = S_OK;
        if (SUCCEEDED(props->GetErrorValue(key, &error))) {
            hr = error;
        }
        if (hr == E_ACCESSDENIED || hr == STG_E_ACCESSDENIED) {
            check(hr, "read WPD object name");
        }
        return {};
    }
    return value ? value.get() : L"";
}

struct Object {
    std::wstring id;
    std::wstring name;
    bool dir;
    bool has_filename = false;
    std::optional<ULONGLONG> size;
};

void object_json(const Object& object, const char* start)
{
    std::cout << start << "\"name\":" << json(object.name) << ",\"is_dir\":"
              << boolean(object.dir) << ",\"size\":";
    if (object.dir) {
        std::cout << '0';
    } else if (object.size) {
        std::cout << *object.size;
    } else {
        throw Error("WPD did not report a size for " + utf8(object.name));
    }
    std::cout << "}\n";
}

class Device {
    Com<IPortableDevice> device =
        create<PortableDeviceFTM, IPortableDevice>("create WPD device client");
    Com<IPortableDeviceContent> content;
    Com<IPortableDeviceProperties> properties;
    Com<IPortableDeviceKeyCollection> object_keys =
        create<PortableDeviceKeyCollection, IPortableDeviceKeyCollection>("create WPD key set");

    Com<IPortableDeviceValues> properties_for(const std::wstring& id,
                                             IPortableDeviceKeyCollection* keys)
    {
        Com<IPortableDeviceValues> props;
        check(properties->GetValues(id.c_str(), keys, props.out()), "read WPD object properties");
        return props;
    }

    Object describe(const std::wstring& id)
    {
        const auto props = properties_for(id, object_keys.get());
        GUID type{};
        HRESULT hr = props->GetGuidValue(WPD_OBJECT_CONTENT_TYPE, &type);
        if (FAILED(hr)) {
            HRESULT error = S_OK;
            if (SUCCEEDED(props->GetErrorValue(WPD_OBJECT_CONTENT_TYPE, &error)) && FAILED(error)) {
                hr = error;
            }
            check(hr, "read WPD object type");
        }
        auto name = string_property(props.get(), WPD_OBJECT_ORIGINAL_FILE_NAME);
        bool has_filename = !name.empty();
        if (!has_filename) {
            name = string_property(props.get(), WPD_OBJECT_NAME);
        }
        ULONGLONG size = 0;
        std::optional<ULONGLONG> known_size;
        if (SUCCEEDED(props->GetUnsignedLargeIntegerValue(WPD_OBJECT_SIZE, &size))) {
            known_size = size;
        }
        return {id, name, type == WPD_CONTENT_TYPE_FOLDER, has_filename, known_size};
    }

    Com<IPortableDeviceValues> new_object(const Object& parent, const std::wstring& name,
                                          const GUID& type)
    {
        auto props = values();
        check(props->SetStringValue(WPD_OBJECT_PARENT_ID, parent.id.c_str()), "set WPD parent");
        check(props->SetStringValue(WPD_OBJECT_NAME, name.c_str()), "set WPD name");
        check(props->SetGuidValue(WPD_OBJECT_CONTENT_TYPE, type), "set WPD object type");
        return props;
    }

public:
    Device(const std::wstring& id, bool write)
    {
        auto client = values();
        check(client->SetStringValue(WPD_CLIENT_NAME, L"Ounce2NX"), "set WPD client name");
        check(client->SetUnsignedIntegerValue(WPD_CLIENT_SECURITY_QUALITY_OF_SERVICE,
                                              SECURITY_IMPERSONATION), "set WPD client security");
        check(client->SetUnsignedIntegerValue(WPD_CLIENT_DESIRED_ACCESS,
                                               write ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ),
              "set WPD access mode");
        check(device->Open(id.c_str(), client.get()), "open WPD device", true);
        check(device->Content(content.out()), "open WPD content");
        check(content->Properties(properties.out()), "open WPD properties");
        for (const PROPERTYKEY& key : {WPD_OBJECT_NAME, WPD_OBJECT_ORIGINAL_FILE_NAME,
                                       WPD_OBJECT_CONTENT_TYPE, WPD_OBJECT_SIZE}) {
            check(object_keys->Add(key), "add WPD property key");
        }
    }

    ~Device() { device->Close(); }

    bool usb()
    {
        auto keys = create<PortableDeviceKeyCollection, IPortableDeviceKeyCollection>(
            "create WPD device key set");
        check(keys->Add(WPD_DEVICE_TRANSPORT), "request WPD device transport");
        auto props = properties_for(WPD_DEVICE_OBJECT_ID, keys.get());
        ULONG transport = WPD_DEVICE_TRANSPORT_UNSPECIFIED;
        if (FAILED(props->GetUnsignedIntegerValue(WPD_DEVICE_TRANSPORT, &transport))) {
            // Some WPD drivers omit transport. Still check for storage objects.
            return true;
        }
        return transport == WPD_DEVICE_TRANSPORT_USB || transport == WPD_DEVICE_TRANSPORT_UNSPECIFIED;
    }

    template<class Visit>
    void children(const Object& parent, Visit visit)
    {
        Com<IEnumPortableDeviceObjectIDs> ids;
        check(content->EnumObjects(0, parent.id.c_str(), nullptr, ids.out()),
              "enumerate WPD folder");
        for (;;) {
            LPWSTR raw = nullptr;
            ULONG count = 0;
            HRESULT hr = ids->Next(1, &raw, &count);
            TaskString id(raw);
            check(hr, "read WPD folder entry");
            if (!count || !visit(describe(id.get()))) {
                return;
            }
        }
    }

    std::optional<Object> child(const Object& parent, const std::wstring& name)
    {
        std::optional<Object> found;
        if (parent.dir) {
            children(parent, [&](Object object) {
                if (same_name(object.name, name)) {
                    found = std::move(object);
                    return false;
                }
                return true;
            });
        }
        return found;
    }

    std::optional<Object> resolve(Object parent, const std::vector<std::wstring>& path)
    {
        for (const auto& name : path) {
            auto next = child(parent, name);
            if (!next) {
                return std::nullopt;
            }
            parent = std::move(*next);
        }
        return parent;
    }

    Object storage(const std::wstring& id)
    {
        auto keys = create<PortableDeviceKeyCollection, IPortableDeviceKeyCollection>(
            "create WPD storage key set");
        check(keys->Add(WPD_FUNCTIONAL_OBJECT_CATEGORY), "request WPD storage category");
        check(keys->Add(WPD_OBJECT_NAME), "request WPD storage name");
        auto props = properties_for(id, keys.get());
        GUID category{};
        if (FAILED(props->GetGuidValue(WPD_FUNCTIONAL_OBJECT_CATEGORY, &category)) ||
            category != WPD_FUNCTIONAL_CATEGORY_STORAGE) {
            throw Error("WPD storage not found: " + utf8(id), not_found);
        }
        return {id, string_property(props.get(), WPD_OBJECT_NAME), true, false, std::nullopt};
    }

    void storages(const std::wstring& id, const std::wstring& friendly,
                  std::vector<std::string>& rows)
    {
        Com<IPortableDeviceCapabilities> caps;
        check(device->Capabilities(caps.out()), "read WPD capabilities");
        Com<IPortableDevicePropVariantCollection> ids;
        check(caps->GetFunctionalObjects(WPD_FUNCTIONAL_CATEGORY_STORAGE, ids.out()),
              "enumerate WPD storages");
        DWORD count = 0;
        check(ids->GetCount(&count), "count WPD storages");
        for (DWORD i = 0; i < count; ++i) {
            Variant value;
            check(ids->GetAt(i, &value.value), "read WPD storage ID");
            if (value.value.vt != VT_LPWSTR) {
                throw Error("invalid WPD storage ID");
            }
            auto store = storage(value.value.pwszVal);
            auto sw = child(store, L"switch");
            // The PKP2NX folder, or its name before PKP1.2-pre3.
            auto root = sw && sw->dir ? child(*sw, L"pkp2nx") : std::nullopt;
            const wchar_t* rootName = L"pkp2nx";
            if (!(root && root->dir) && sw && sw->dir) {
                root = child(*sw, L"ounce2nx");
                rootName = L"ounce2nx";
            }
            rows.push_back("{\"device_id\":" + json(id) + ",\"device_name\":" + json(friendly) +
                           ",\"storage_id\":" + json(store.id) + ",\"storage_name\":" +
                           json(store.name) + ",\"has_switch\":" + boolean(sw && sw->dir) +
                           ",\"has_root\":" + boolean(root && root->dir) + ",\"root\":" +
                           json(root && root->dir ? std::wstring_view(rootName) : std::wstring_view()) + "}");
        }
    }

    void mkdirs(Object parent, const std::vector<std::wstring>& path)
    {
        for (const auto& name : path) {
            auto next = child(parent, name);
            if (next) {
                if (!next->dir) {
                    throw Error("cannot create folder over an MTP file: " + utf8(name));
                }
                parent = std::move(*next);
                continue;
            }
            auto props = new_object(parent, name, WPD_CONTENT_TYPE_FOLDER);
            check(props->SetStringValue(WPD_OBJECT_ORIGINAL_FILE_NAME, name.c_str()),
                  "set WPD folder filename");
            LPWSTR raw = nullptr;
            HRESULT hr = content->CreateObjectWithPropertiesOnly(props.get(), &raw);
            TaskString id(raw);
            check(hr, "create WPD folder");
            parent = {id.get(), name, true, true, std::nullopt};
        }
    }

    void remove(const Object& object)
    {
        auto ids = create<PortableDevicePropVariantCollection, IPortableDevicePropVariantCollection>(
            "create WPD deletion list");
        PROPVARIANT id{};
        id.vt = VT_LPWSTR;
        id.pwszVal = const_cast<LPWSTR>(object.id.c_str()); // Add copies the value.
        check(ids->Add(&id), "add WPD deletion ID");
        Com<IPortableDevicePropVariantCollection> results;
        check(content->Delete(PORTABLE_DEVICE_DELETE_NO_RECURSION, ids.get(), results.out()),
              "delete WPD object");
        Variant result;
        if (!results.get()) {
            throw Error("WPD returned no deletion result");
        }
        check(results->GetAt(0, &result.value), "read WPD deletion result");
        if (result.value.vt != VT_ERROR) {
            throw Error("invalid WPD deletion result");
        }
        check(result.value.scode, "delete WPD object");
    }

    void rename(const Object& parent, const Object& object, const std::wstring& name)
    {
        validate_name(name);
        auto collision = child(parent, name);
        if (collision && collision->id != object.id) {
            throw Error("MTP destination already exists: " + utf8(name));
        }
        const auto& key = object.has_filename ? WPD_OBJECT_ORIGINAL_FILE_NAME : WPD_OBJECT_NAME;
        auto props = values();
        check(props->SetStringValue(key, name.c_str()), "set new WPD name");
        Com<IPortableDeviceValues> results;
        HRESULT hr = properties->SetValues(object.id.c_str(), props.get(), results.out());
        check(hr, "rename WPD object");
        HRESULT result = S_OK;
        if (results.get()) {
            HRESULT status = results->GetErrorValue(key, &result);
            if (SUCCEEDED(status)) {
                check(result, "rename WPD object");
                return;
            }
        }
        if (hr != S_OK) {
            throw Error("WPD returned no result for the name property");
        }
    }

    void get(const Object& object, const wchar_t* path);
    void put(const Object& parent, const std::wstring& name, const wchar_t* path,
             ULONGLONG offset, std::optional<ULONGLONG> length);
};

struct File {
    HANDLE handle;
    File(const wchar_t* path, DWORD access, DWORD share, DWORD creation)
        : handle(CreateFileW(path, access, share, nullptr, creation, FILE_ATTRIBUTE_NORMAL,
                             nullptr))
    {
        check_win32(handle != INVALID_HANDLE_VALUE, "open local file");
    }
    ~File() { CloseHandle(handle); }
};

std::vector<BYTE> transfer_buffer(DWORD hint)
{
    return std::vector<BYTE>(hint ? std::min<DWORD>(hint, 4 << 20) : 64 << 10);
}

void Device::get(const Object& object, const wchar_t* path)
{
    if (object.dir) {
        throw Error("cannot download an MTP folder as a file");
    }
    Com<IPortableDeviceResources> resources;
    check(content->Transfer(resources.out()), "open WPD resources");
    Com<IStream> stream;
    DWORD hint = 0;
    check(resources->GetStream(object.id.c_str(), WPD_RESOURCE_DEFAULT, STGM_READ, &hint,
                               stream.out()), "open WPD download stream");
    auto buffer = transfer_buffer(hint);
    // Stage next to the destination so a failed download keeps the old file intact.
    std::wstring temp = std::wstring(path) + L".o2n-mtp-" + std::to_wstring(GetCurrentProcessId());
    bool created = false;
    try {
        {
            File file(temp.c_str(), GENERIC_WRITE, 0, CREATE_NEW);
            created = true;
            ULONGLONG total = 0;
            for (;;) {
                ULONG got = 0;
                check(stream->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &got),
                      "read WPD download stream");
                if (!got) {
                    break;
                }
                DWORD wrote = 0;
                check_win32(WriteFile(file.handle, buffer.data(), got, &wrote, nullptr),
                            "write local file");
                if (wrote != got) {
                    throw Error("short write to local file");
                }
                total += got;
            }
            if (object.size && total != *object.size) {
                throw Error("WPD download size does not match the object size");
            }
        }
        check_win32(MoveFileExW(temp.c_str(), path, MOVEFILE_REPLACE_EXISTING), "save local file");
    } catch (...) {
        if (created) {
            DeleteFileW(temp.c_str());
        }
        throw;
    }
}

void Device::put(const Object& parent, const std::wstring& name, const wchar_t* path,
                 ULONGLONG offset, std::optional<ULONGLONG> length)
{
    File file(path, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    LARGE_INTEGER size{};
    check_win32(GetFileSizeEx(file.handle, &size), "read local file size");
    auto end = static_cast<ULONGLONG>(size.QuadPart);
    if (offset > end || (length && *length > end - offset)) {
        throw Error("upload range exceeds local file size");
    }
    ULONGLONG left = length.value_or(end - offset);
    LARGE_INTEGER start{};
    start.QuadPart = static_cast<LONGLONG>(offset);
    check_win32(SetFilePointerEx(file.handle, start, nullptr, FILE_BEGIN), "seek local file");
    if (child(parent, name)) {
        throw Error("MTP destination already exists: " + utf8(name));
    }
    auto props = new_object(parent, name, WPD_CONTENT_TYPE_GENERIC_FILE);
    check(props->SetStringValue(WPD_OBJECT_ORIGINAL_FILE_NAME, name.c_str()), "set WPD filename");
    check(props->SetGuidValue(WPD_OBJECT_FORMAT, WPD_OBJECT_FORMAT_UNSPECIFIED),
          "set WPD file format");
    check(props->SetUnsignedLargeIntegerValue(WPD_OBJECT_SIZE, left), "set WPD file size");
    Com<IStream> stream;
    DWORD hint = 0;
    check(content->CreateObjectWithPropertiesAndData(props.get(), stream.out(), &hint, nullptr),
          "open WPD upload stream");
    try {
        if (left) {
            auto buffer = transfer_buffer(hint);
            while (left) {
                auto count = static_cast<DWORD>(std::min<ULONGLONG>(left, buffer.size()));
                DWORD got = 0;
                check_win32(ReadFile(file.handle, buffer.data(), count, &got, nullptr),
                            "read local file");
                if (!got) {
                    throw Error("local file ended before the upload range was complete");
                }
                for (ULONG done = 0; done < got;) {
                    ULONG wrote = 0;
                    check(stream->Write(buffer.data() + done, got - done, &wrote),
                          "write WPD upload stream");
                    if (!wrote) {
                        throw Error("WPD upload stream stopped accepting data");
                    }
                    done += wrote;
                }
                left -= got;
            }
        }
        // Commit also creates a zero-byte object, with no Write call.
        check(stream->Commit(STGC_DEFAULT), "commit WPD upload");
    } catch (...) {
        stream->Revert();
        throw;
    }
}

struct DeviceIds {
    std::vector<LPWSTR> ids;
    ~DeviceIds() { for (auto id : ids) CoTaskMemFree(id); }
};

void storages()
{
    auto manager = create<PortableDeviceManager, IPortableDeviceManager>("create WPD manager");
    DWORD count = 0;
    check(manager->GetDevices(nullptr, &count), "count WPD devices");
    if (!count) {
        return;
    }
    DeviceIds devices{std::vector<LPWSTR>(count)};
    check(manager->GetDevices(devices.ids.data(), &count), "enumerate WPD devices");
    std::vector<std::string> rows;
    std::optional<Error> failure;
    for (DWORD i = 0; i < count; ++i) {
        const auto id = devices.ids[i];
        try {
            Device device(id, false);
            if (!device.usb()) {
                continue;
            }
            DWORD chars = 0;
            std::wstring friendly;
            if (SUCCEEDED(manager->GetDeviceFriendlyName(id, nullptr, &chars)) && chars) {
                std::vector<wchar_t> buffer(chars);
                if (SUCCEEDED(manager->GetDeviceFriendlyName(id, buffer.data(), &chars))) {
                    friendly = buffer.data();
                }
            }
            device.storages(id, friendly, rows);
        } catch (const Error& e) {
            if (!failure || e.status == access_denied) {
                failure = e;
            }
        }
    }
    if (rows.empty() && failure) {
        throw *failure;
    }
    for (const auto& row : rows) {
        std::cout << row << '\n';
    }
}

ULONGLONG number(const wchar_t* arg)
{
    auto text = utf8(arg);
    ULONGLONG value = 0;
    auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end) {
        throw Error("invalid byte count: " + text);
    }
    return value;
}

void run(int argc, wchar_t** argv)
{
    const std::wstring_view cmd = argc > 1 ? argv[1] : L"";
    if (argc == 2 && cmd == L"--version") {
        std::cout << "o2n-mtp 1\n";
        return;
    }
    if (argc == 2 && cmd == L"storages") {
        Apartment com;
        storages();
        return;
    }
    ULONGLONG offset = 0;
    std::optional<ULONGLONG> length;
    if (cmd == L"put" && argc >= 6 && argc <= 10 && argc % 2 == 0) {
        bool has_offset = false;
        for (int i = 6; i < argc; i += 2) {
            std::wstring_view option = argv[i];
            if (option == L"--offset" && !has_offset) {
                offset = number(argv[i + 1]);
                has_offset = true;
            } else if (option == L"--length" && !length) {
                length = number(argv[i + 1]);
            } else {
                throw Error("unexpected put option: " + utf8(option));
            }
        }
    } else if (!((argc == 5 && (cmd == L"list" || cmd == L"stat" || cmd == L"mkdirs" ||
                                cmd == L"rm" || cmd == L"rmdir")) ||
                 (argc == 6 && (cmd == L"get" || cmd == L"rename")))) {
        throw Error("usage: o2n-mtp --version | storages | "
                    "{list,stat,mkdirs,rm,rmdir,get,put,rename} DEVICE STORAGE PATH [ARGS]");
    }
    auto path = components(argv[4]);
    const bool deleting = cmd == L"rm" || cmd == L"rmdir";
    if (path.empty() && (deleting || cmd == L"put" || cmd == L"rename")) {
        throw Error("cannot modify the MTP storage root");
    }
    Apartment com;
    Device device(argv[2], deleting || cmd == L"mkdirs" || cmd == L"put" || cmd == L"rename");
    auto storage = device.storage(argv[3]);
    if (cmd == L"mkdirs") {
        device.mkdirs(storage, path);
        return;
    }
    if (cmd == L"put" || cmd == L"rename") {
        auto name = path.back();
        path.pop_back();
        auto parent = device.resolve(storage, path);
        if (!parent || !parent->dir) {
            throw Error("MTP parent folder not found", not_found);
        }
        if (cmd == L"put") {
            device.put(*parent, name, argv[5], offset, length);
        } else {
            auto object = device.child(*parent, name);
            if (!object) {
                throw Error("MTP object not found: " + utf8(name), not_found);
            }
            device.rename(*parent, *object, argv[5]);
        }
        return;
    }
    auto object = device.resolve(storage, path);
    if (cmd == L"stat") {
        if (object) {
            object_json(*object, "{\"exists\":true,");
        } else {
            std::cout << "{\"exists\":false,\"is_dir\":false,\"size\":null}\n";
        }
    } else if (cmd == L"list") {
        if (object && object->dir) {
            device.children(*object, [](const Object& child) {
                object_json(child, "{");
                return true;
            });
        }
    } else if (!object) {
        throw Error("MTP object not found: " + utf8(argv[4]), not_found);
    } else if (deleting) {
        if (object->dir != (cmd == L"rmdir")) {
            throw Error("MTP object is not the requested type", not_found);
        }
        if (object->dir) {
            bool empty = true;
            device.children(*object, [&empty](const Object&) {
                empty = false;
                return false;
            });
            if (!empty) {
                throw Error("MTP folder is not empty", not_found);
            }
        }
        device.remove(*object);
    } else {
        device.get(*object, argv[5]);
    }
}
} // namespace

int wmain(int argc, wchar_t** argv)
{
    try {
        run(argc, argv);
        return 0;
    } catch (const Error& e) {
        std::cerr << "o2n-mtp: " << e.what() << '\n';
        return e.status;
    } catch (const std::exception& e) {
        std::cerr << "o2n-mtp: " << e.what() << '\n';
        return 1;
    }
}
