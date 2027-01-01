#ifndef QRETRO_UNLOAD_H
#define QRETRO_UNLOAD_H

/* Windows: frees a core's DLL once nothing can be running in it any more.
 *
 * A core that leaves a thread behind after retro_deinit() would crash the
 * program the moment its code is unmapped, so every other thread's position
 * and stack are checked for addresses inside the DLL first. A stack also holds
 * old, unused values, so this can only err towards keeping the DLL. */

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#include <cstring>
#include <map>
#include <mutex>
#ifdef _MSC_VER
#include <intrin.h>
#define QRETRO_CALLER() _ReturnAddress()
#else
#define QRETRO_CALLER() __builtin_return_address(0)
#endif

/* Some cores (LRPS2: 108 MB every start) never give back memory they reserved
 * with VirtualAlloc. The calls of each core are counted through its own import
 * table, so what is still there after the core is gone can be freed. */
struct QRetroCoreMemory
{
  struct Block
  {
    ULONG_PTR caller; /* an address inside the core */
    SIZE_T size;
  };
  std::mutex mutex;
  std::map<void *, Block> blocks;

  static QRetroCoreMemory &instance()
  {
    /* Never destroyed: a core that stays loaded may still call in here while
     * the program closes */
    static QRetroCoreMemory &memory = *new QRetroCoreMemory;
    return memory;
  }

  static LPVOID WINAPI alloc(LPVOID address, SIZE_T size, DWORD type, DWORD protect)
  {
    const auto caller = reinterpret_cast<ULONG_PTR>(QRETRO_CALLER());
    const LPVOID result = VirtualAlloc(address, size, type, protect);
    const DWORD error = GetLastError();
    /* Committing part of a block that is already reserved is no new block */
    if (result && (!address || (type & MEM_RESERVE)))
    {
      QRetroCoreMemory &memory = instance();
      std::lock_guard<std::mutex> lock(memory.mutex);
      memory.blocks[result] = { caller, size };
    }
    SetLastError(error);
    return result;
  }

  static BOOL WINAPI free(LPVOID address, SIZE_T size, DWORD type)
  {
    return freeEx(GetCurrentProcess(), address, size, type);
  }

  static BOOL WINAPI freeEx(HANDLE process, LPVOID address, SIZE_T size, DWORD type)
  {
    QRetroCoreMemory &memory = instance();
    /* Held during the call, or another thread could be given the same address in between */
    std::lock_guard<std::mutex> lock(memory.mutex);
    const BOOL ok = VirtualFreeEx(process, address, size, type);
    if (ok && (type & MEM_RELEASE))
    {
      const DWORD error = GetLastError();
      memory.blocks.erase(address);
      SetLastError(error);
    }
    return ok;
  }

  /* Points the core's own imports of these three functions here */
  static void watch(HMODULE library)
  {
    const auto base = reinterpret_cast<BYTE *>(library);
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(
      base + reinterpret_cast<const IMAGE_DOS_HEADER *>(base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY &imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!imports.VirtualAddress)
      return;
    for (auto dll = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR *>(base + imports.VirtualAddress);
         dll->Name; dll++)
    {
      if (!dll->OriginalFirstThunk)
        continue;
      auto name = reinterpret_cast<const IMAGE_THUNK_DATA *>(base + dll->OriginalFirstThunk);
      auto slot = reinterpret_cast<IMAGE_THUNK_DATA *>(base + dll->FirstThunk);
      for (; name->u1.AddressOfData; name++, slot++)
      {
        if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal))
          continue;
        const char *function = reinterpret_cast<const char *>(
          reinterpret_cast<const IMAGE_IMPORT_BY_NAME *>(base + name->u1.AddressOfData)->Name);
        ULONG_PTR target = 0;
        if (!strcmp(function, "VirtualAlloc"))
          target = reinterpret_cast<ULONG_PTR>(&QRetroCoreMemory::alloc);
        else if (!strcmp(function, "VirtualFree"))
          target = reinterpret_cast<ULONG_PTR>(&QRetroCoreMemory::free);
        else if (!strcmp(function, "VirtualFreeEx"))
          target = reinterpret_cast<ULONG_PTR>(&QRetroCoreMemory::freeEx);
        DWORD old;
        if (target && VirtualProtect(&slot->u1.Function, sizeof(slot->u1.Function), PAGE_READWRITE, &old))
        {
          slot->u1.Function = target;
          VirtualProtect(&slot->u1.Function, sizeof(slot->u1.Function), old, &old);
        }
      }
    }
  }

  /* Frees what the core that was in [lo, hi) left behind; returns the bytes */
  static SIZE_T release(ULONG_PTR lo, ULONG_PTR hi)
  {
    QRetroCoreMemory &memory = instance();
    std::lock_guard<std::mutex> lock(memory.mutex);
    SIZE_T freed = 0;
    for (auto it = memory.blocks.begin(); it != memory.blocks.end();)
    {
      if (it->second.caller < lo || it->second.caller >= hi)
      {
        ++it;
        continue;
      }
      /* Only a block that still is the one the core made */
      MEMORY_BASIC_INFORMATION region;
      if (VirtualQuery(it->first, &region, sizeof(region)) && region.State != MEM_FREE &&
          region.Type == MEM_PRIVATE && region.AllocationBase == it->first &&
          VirtualFree(it->first, 0, MEM_RELEASE))
        freed += it->second.size;
      it = memory.blocks.erase(it);
    }
    return freed;
  }
};

/* True when another thread of this process is, or may return, inside [lo, hi) */
inline bool qretroThreadsInside(ULONG_PTR lo, ULONG_PTR hi)
{
  const DWORD process = GetCurrentProcessId(), self = GetCurrentThreadId();
  const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  bool inside = false;

  if (snapshot == INVALID_HANDLE_VALUE)
    return true;

  THREADENTRY32 entry;
  entry.dwSize = sizeof(entry);
  for (BOOL more = Thread32First(snapshot, &entry); more && !inside;
       more = Thread32Next(snapshot, &entry))
  {
    if (entry.th32OwnerProcessID != process || entry.th32ThreadID == self)
      continue;
    const HANDLE thread = OpenThread(
      THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, entry.th32ThreadID);
    if (!thread)
    {
      /* Already gone, or one we can't look at */
      inside = GetLastError() != ERROR_INVALID_PARAMETER;
      continue;
    }
    if (SuspendThread(thread) != static_cast<DWORD>(-1))
    {
      /* Nothing here may allocate or lock: the thread could hold that lock */
      CONTEXT context;
      context.ContextFlags = CONTEXT_CONTROL;
      if (GetThreadContext(thread, &context))
      {
#ifdef _WIN64
        const ULONG_PTR ip = context.Rip, sp = context.Rsp;
#else
        const ULONG_PTR ip = context.Eip, sp = context.Esp;
#endif
        MEMORY_BASIC_INFORMATION region;
        inside = ip >= lo && ip < hi;
        if (!inside && VirtualQuery(reinterpret_cast<LPCVOID>(sp), &region, sizeof(region)) &&
            region.State == MEM_COMMIT && !(region.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        {
          const ULONG_PTR end = reinterpret_cast<ULONG_PTR>(region.BaseAddress) + region.RegionSize;
          for (ULONG_PTR at = sp & ~(sizeof(ULONG_PTR) - 1); at + sizeof(ULONG_PTR) <= end && !inside;
               at += sizeof(ULONG_PTR))
          {
            const ULONG_PTR value = *reinterpret_cast<const ULONG_PTR *>(at);
            inside = value >= lo && value < hi;
          }
        }
      }
      ResumeThread(thread);
    }
    CloseHandle(thread);
  }
  CloseHandle(snapshot);
  return inside;
}

/* Frees the DLL and returns true, or leaves it loaded and returns false when
 * a thread is still in it after `waitMs` */
inline bool qretroFreeCore(HMODULE library, SIZE_T *leftBehind, int waitMs = 250)
{
  const auto base = reinterpret_cast<ULONG_PTR>(library);
  const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
  const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(base + dos->e_lfanew);
  const ULONG_PTR end = base + nt->OptionalHeader.SizeOfImage;

  /* A thread that just ended its work can need a moment to leave */
  for (int waited = 0; qretroThreadsInside(base, end); waited += 10)
  {
    if (waited >= waitMs)
      return false;
    Sleep(10);
  }
  if (!FreeLibrary(library))
    return false;
  /* Something else may still hold the DLL; then its memory stays too */
  HMODULE still = nullptr;
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(base), &still))
    return false;
  *leftBehind = QRetroCoreMemory::release(base, end);
  return true;
}
#endif

#endif
