#include "startup_task.hpp"

#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <taskschd.h>
#include <wrl/client.h>

#include <filesystem>
#include <format>

namespace rambai {

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kTaskName[] = L"RamBaiAutoStart";

class UniqueBstr {
public:
    explicit UniqueBstr(const wchar_t* s) noexcept : bstr_(s ? SysAllocString(s) : nullptr) {}
    explicit UniqueBstr(const std::wstring& s) noexcept : bstr_(SysAllocString(s.c_str())) {}
    ~UniqueBstr() noexcept {
        if (bstr_) {
            SysFreeString(bstr_);
        }
    }

    UniqueBstr(const UniqueBstr&) = delete;
    UniqueBstr& operator=(const UniqueBstr&) = delete;

    [[nodiscard]] BSTR get() const noexcept { return bstr_; }
    explicit operator bool() const noexcept { return bstr_ != nullptr; }

private:
    BSTR bstr_ = nullptr;
};

class ScopedComFallback {
public:
    ScopedComFallback() noexcept = default;
    ~ScopedComFallback() noexcept {
        if (owned_) {
            CoUninitialize();
        }
    }
    ScopedComFallback(const ScopedComFallback&) = delete;
    ScopedComFallback& operator=(const ScopedComFallback&) = delete;

    bool init() noexcept {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (SUCCEEDED(hr)) {
            owned_ = true;
            return true;
        }
        return hr == RPC_E_CHANGED_MODE;
    }

private:
    bool owned_ = false;
};

std::wstring get_executable_path() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return {};
        }
        if (len < buf.size()) {
            buf.resize(len);
            return buf;
        }
        if (buf.size() >= 32768) {
            return {};
        }
        buf.resize(buf.size() * 2);
    }
}

HRESULT connect_root_folder(
    ScopedComFallback& com_guard,
    ComPtr<ITaskService>& service,
    ComPtr<ITaskFolder>& root_folder
) noexcept {
    HRESULT hr = CoCreateInstance(
        CLSID_TaskScheduler,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&service)
    );
    if (hr == CO_E_NOTINITIALIZED && com_guard.init()) {
        hr = CoCreateInstance(
            CLSID_TaskScheduler,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&service)
        );
    }
    if (FAILED(hr)) {
        return hr;
    }

    VARIANT empty{};
    VariantInit(&empty);
    hr = service->Connect(empty, empty, empty, empty);
    if (FAILED(hr)) {
        return hr;
    }

    UniqueBstr root_path(L"\\");
    if (!root_path) {
        return E_OUTOFMEMORY;
    }
    return service->GetFolder(root_path.get(), &root_folder);
}

void set_error(std::wstring* out, const wchar_t* context, HRESULT hr) {
    if (out) {
        *out = std::format(L"{} (0x{:08X})", context, static_cast<unsigned long>(hr));
    }
}

}  // namespace

bool is_startup_task_enabled() noexcept {
    ScopedComFallback com_guard;
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> root_folder;
    if (FAILED(connect_root_folder(com_guard, service, root_folder))) {
        return false;
    }

    UniqueBstr task_name(kTaskName);
    if (!task_name) {
        return false;
    }

    ComPtr<IRegisteredTask> task;
    if (FAILED(root_folder->GetTask(task_name.get(), &task)) || !task) {
        return false;
    }

    VARIANT_BOOL enabled = VARIANT_FALSE;
    if (FAILED(task->get_Enabled(&enabled))) {
        return false;
    }
    return enabled == VARIANT_TRUE;
}

bool set_startup_task_enabled(bool enable, std::wstring* error_out) {
    ScopedComFallback com_guard;
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> root_folder;
    HRESULT hr = connect_root_folder(com_guard, service, root_folder);
    if (FAILED(hr)) {
        set_error(error_out, L"Could not connect to Windows Task Scheduler", hr);
        return false;
    }

    UniqueBstr task_name(kTaskName);
    if (!task_name) {
        set_error(error_out, L"Out of memory", E_OUTOFMEMORY);
        return false;
    }

    if (!enable) {
        hr = root_folder->DeleteTask(task_name.get(), 0);
        if (SUCCEEDED(hr) || hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) {
            return true;
        }
        set_error(error_out, L"Could not remove startup task", hr);
        return false;
    }

    const std::wstring exe_str = get_executable_path();
    if (exe_str.empty()) {
        set_error(error_out, L"Could not resolve RamBai executable path", HRESULT_FROM_WIN32(GetLastError()));
        return false;
    }

    const std::filesystem::path exe_path(exe_str);
    const std::wstring exe_dir = exe_path.parent_path().wstring();

    ComPtr<ITaskDefinition> task_def;
    hr = service->NewTask(0, &task_def);
    if (FAILED(hr) || !task_def) {
        set_error(error_out, L"Could not create startup task definition", hr);
        return false;
    }

    ComPtr<IRegistrationInfo> reg_info;
    if (SUCCEEDED(task_def->get_RegistrationInfo(&reg_info)) && reg_info) {
        UniqueBstr author(L"leebayouk");
        UniqueBstr desc(L"Start RamBai memory cleaner minimized to the system tray with elevated privileges for live RAM monitoring and auto-cleaning.");
        if (author) {
            reg_info->put_Author(author.get());
        }
        if (desc) {
            reg_info->put_Description(desc.get());
        }
    }

    ComPtr<IPrincipal> principal;
    hr = task_def->get_Principal(&principal);
    if (FAILED(hr) || !principal) {
        set_error(error_out, L"Could not configure task privileges", hr);
        return false;
    }
    if (FAILED(hr = principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN)) ||
        FAILED(hr = principal->put_RunLevel(TASK_RUNLEVEL_HIGHEST))) {
        set_error(error_out, L"Could not set elevated startup privileges", hr);
        return false;
    }

    ComPtr<ITaskSettings> settings;
    if (SUCCEEDED(task_def->get_Settings(&settings)) && settings) {
        settings->put_StartWhenAvailable(VARIANT_TRUE);
        settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE);
        settings->put_StopIfGoingOnBatteries(VARIANT_FALSE);
        settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW);
        settings->put_Enabled(VARIANT_TRUE);
        UniqueBstr no_limit(L"PT0S");
        if (no_limit) {
            settings->put_ExecutionTimeLimit(no_limit.get());
        }
    }

    ComPtr<ITriggerCollection> triggers;
    hr = task_def->get_Triggers(&triggers);
    if (FAILED(hr) || !triggers) {
        set_error(error_out, L"Could not access startup triggers", hr);
        return false;
    }

    ComPtr<ITrigger> trigger;
    hr = triggers->Create(TASK_TRIGGER_LOGON, &trigger);
    if (FAILED(hr) || !trigger) {
        set_error(error_out, L"Could not create logon trigger", hr);
        return false;
    }

    ComPtr<ILogonTrigger> logon_trigger;
    if (SUCCEEDED(trigger.As(&logon_trigger)) && logon_trigger) {
        UniqueBstr trig_id(L"RamBaiLogonTrigger");
        if (trig_id) {
            logon_trigger->put_Id(trig_id.get());
        }
        logon_trigger->put_Enabled(VARIANT_TRUE);
    }

    ComPtr<IActionCollection> actions;
    hr = task_def->get_Actions(&actions);
    if (FAILED(hr) || !actions) {
        set_error(error_out, L"Could not access startup actions", hr);
        return false;
    }

    ComPtr<IAction> action;
    hr = actions->Create(TASK_ACTION_EXEC, &action);
    if (FAILED(hr) || !action) {
        set_error(error_out, L"Could not create launch action", hr);
        return false;
    }

    ComPtr<IExecAction> exec_action;
    hr = action.As(&exec_action);
    if (FAILED(hr) || !exec_action) {
        set_error(error_out, L"Could not configure executable action", hr);
        return false;
    }

    UniqueBstr b_path(exe_path.wstring());
    UniqueBstr b_args(L"--minimized");
    UniqueBstr b_dir(exe_dir);
    if (!b_path || !b_args || !b_dir) {
        set_error(error_out, L"Out of memory", E_OUTOFMEMORY);
        return false;
    }
    if (FAILED(hr = exec_action->put_Path(b_path.get())) ||
        FAILED(hr = exec_action->put_Arguments(b_args.get())) ||
        FAILED(hr = exec_action->put_WorkingDirectory(b_dir.get()))) {
        set_error(error_out, L"Could not set startup executable path", hr);
        return false;
    }

    VARIANT empty{};
    VariantInit(&empty);
    ComPtr<IRegisteredTask> registered;
    hr = root_folder->RegisterTaskDefinition(
        task_name.get(),
        task_def.Get(),
        TASK_CREATE_OR_UPDATE,
        empty,
        empty,
        TASK_LOGON_INTERACTIVE_TOKEN,
        empty,
        &registered
    );
    if (FAILED(hr)) {
        set_error(error_out, L"Could not register startup task", hr);
        return false;
    }
    return true;
}

}  // namespace rambai
