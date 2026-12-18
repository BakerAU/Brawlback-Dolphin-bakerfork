// Copyright 2025 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Common/MemArena.h"

#include <unistd.h>

#include "Common/Assert.h"
#include "Common/Logging/Log.h"

namespace Common
{
bool MemArena::IsValidMappingRange(s64 offset, size_t size, const char* caller) const
{
  const bool segment_not_allocated = (m_shm_address == 0);
  if (segment_not_allocated)
  {
    ERROR_LOG_FMT(MEMMAP, "{} failed: no shared memory segment allocated", caller);
    return false;
  }

  const bool offset_out_of_bounds = (offset < 0 || static_cast<u64>(offset) >= m_shm_size);
  if (offset_out_of_bounds)
  {
    ERROR_LOG_FMT(MEMMAP, "{} failed: offset exceeds shared memory segment", caller);
    return false;
  }

  const bool empty_range = (size == 0);
  if (empty_range)
  {
    ERROR_LOG_FMT(MEMMAP, "{} failed: mapping size is zero", caller);
    return false;
  }

  const bool range_out_of_bounds = (size > m_shm_size - static_cast<u64>(offset));
  if (range_out_of_bounds)
  {
    ERROR_LOG_FMT(MEMMAP, "{} failed: range exceeds shared memory segment", caller);
    return false;
  }

  return true;
}

MemArena::MemArena() = default;
MemArena::~MemArena() = default;

void MemArena::GrabSHMSegment(size_t size, std::string_view base_name)
{
  kern_return_t retval = vm_allocate(mach_task_self(), &m_shm_address, size, VM_FLAGS_ANYWHERE);
  if (retval != KERN_SUCCESS)
  {
    ERROR_LOG_FMT(MEMMAP, "GrabSHMSegment failed: vm_allocate returned {0:#x}", retval);

    m_shm_address = 0;

    return;
  }

  // Views are remapped directly from this allocation so that offset and size select
  // exactly the requested range, including ranges that cross Mach VM region boundaries.
  m_shm_size = size;
}

void MemArena::ReleaseSHMSegment()
{
  if (m_shm_address != 0)
  {
    vm_deallocate(mach_task_self(), m_shm_address, m_shm_size);
  }

  m_shm_address = 0;
  m_shm_size = 0;
}

void* MemArena::CreateView(s64 offset, size_t size)
{
  if (!IsValidMappingRange(offset, size, __func__))
    return nullptr;

  vm_address_t address = 0;
  vm_prot_t current_protection = VM_PROT_NONE;
  vm_prot_t maximum_protection = VM_PROT_NONE;

  const kern_return_t retval = vm_remap(
      mach_task_self(), &address, size, 0, VM_FLAGS_ANYWHERE, mach_task_self(),
      m_shm_address + static_cast<vm_address_t>(offset), false, &current_protection,
      &maximum_protection, VM_INHERIT_DEFAULT);

  if (retval != KERN_SUCCESS)
  {
    ERROR_LOG_FMT(MEMMAP, "CreateView failed: vm_remap returned {0:#x}", retval);
    return nullptr;
  }

  return reinterpret_cast<void*>(address);
}

void MemArena::ReleaseView(void* view, size_t size)
{
  vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(view), size);
}

u8* MemArena::ReserveMemoryRegion(size_t memory_size)
{
  vm_address_t address = 0;

  kern_return_t retval = vm_allocate(mach_task_self(), &address, memory_size, VM_FLAGS_ANYWHERE);
  if (retval != KERN_SUCCESS)
  {
    ERROR_LOG_FMT(MEMMAP, "ReserveMemoryRegion: vm_allocate returned {0:#x}", retval);
    return nullptr;
  }

  retval = vm_protect(mach_task_self(), address, memory_size, true, VM_PROT_NONE);
  if (retval != KERN_SUCCESS)
  {
    ERROR_LOG_FMT(MEMMAP, "ReserveMemoryRegion failed: vm_prot returned {0:#x}", retval);
    return nullptr;
  }

  m_region_address = address;
  m_region_size = memory_size;

  return reinterpret_cast<u8*>(m_region_address);
}

void MemArena::ReleaseMemoryRegion()
{
  if (m_region_address != 0)
  {
    vm_deallocate(mach_task_self(), m_region_address, m_region_size);
  }

  m_region_address = 0;
  m_region_size = 0;
}

void* MemArena::MapInMemoryRegion(s64 offset, size_t size, void* base, bool writeable)
{
  if (!IsValidMappingRange(offset, size, __func__))
    return nullptr;

  vm_address_t address = reinterpret_cast<vm_address_t>(base);
  vm_prot_t current_protection = VM_PROT_NONE;
  vm_prot_t maximum_protection = VM_PROT_NONE;

  const kern_return_t retval = vm_remap(
      mach_task_self(), &address, size, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, mach_task_self(),
      m_shm_address + static_cast<vm_address_t>(offset), false, &current_protection,
      &maximum_protection, VM_INHERIT_DEFAULT);
  if (retval != KERN_SUCCESS)
  {
    ERROR_LOG_FMT(MEMMAP, "MapInMemoryRegion failed: vm_remap returned {0:#x}", retval);
    return nullptr;
  }

  if (!writeable && !ChangeMappingProtection(reinterpret_cast<void*>(address), size, false))
  {
    UnmapFromMemoryRegion(reinterpret_cast<void*>(address), size);
    return nullptr;
  }

  return reinterpret_cast<void*>(address);
}

bool MemArena::ChangeMappingProtection(void* view, size_t size, bool writeable)
{
  vm_address_t address = reinterpret_cast<vm_address_t>(view);
  vm_prot_t prot = VM_PROT_READ;
  if (writeable)
    prot |= VM_PROT_WRITE;

  kern_return_t retval = vm_protect(mach_task_self(), address, size, false, prot);
  if (retval != KERN_SUCCESS)
    ERROR_LOG_FMT(MEMMAP, "ChangeMappingProtection failed: vm_protect returned {0:#x}", retval);

  return retval == KERN_SUCCESS;
}

void MemArena::UnmapFromMemoryRegion(void* view, size_t size)
{
  vm_address_t address = reinterpret_cast<vm_address_t>(view);

  kern_return_t retval =
      vm_allocate(mach_task_self(), &address, size, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE);
  if (retval != KERN_SUCCESS)
  {
    ERROR_LOG_FMT(MEMMAP, "UnmapFromMemoryRegion failed: vm_allocate returned {0:#x}", retval);
    return;
  }

  retval = vm_protect(mach_task_self(), address, size, true, VM_PROT_NONE);
  if (retval != KERN_SUCCESS)
  {
    ERROR_LOG_FMT(MEMMAP, "UnmapFromMemoryRegion failed: vm_prot returned {0:#x}", retval);
  }
}

size_t MemArena::GetPageSize() const
{
  return getpagesize();
}

LazyMemoryRegion::LazyMemoryRegion() = default;

LazyMemoryRegion::~LazyMemoryRegion()
{
  Release();
}

void* LazyMemoryRegion::Create(size_t size)
{
  ASSERT(!m_memory);

  if (size == 0)
    return nullptr;

  vm_address_t memory = 0;

  kern_return_t retval = vm_allocate(mach_task_self(), &memory, size, VM_FLAGS_ANYWHERE);
  if (retval != KERN_SUCCESS)
  {
    ERROR_LOG_FMT(MEMMAP, "Failed to allocate memory space: {0:#x}", retval);
    return nullptr;
  }

  m_memory = reinterpret_cast<void*>(memory);
  m_size = size;

  return m_memory;
}

void LazyMemoryRegion::Clear()
{
  ASSERT(m_memory);

  vm_address_t new_memory = reinterpret_cast<vm_address_t>(m_memory);

  kern_return_t retval =
      vm_allocate(mach_task_self(), &new_memory, m_size, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE);
  if (retval != KERN_SUCCESS)
  {
    ERROR_LOG_FMT(MEMMAP, "Failed to reallocate memory space: {0:#x}", retval);

    m_memory = nullptr;

    return;
  }

  m_memory = reinterpret_cast<void*>(new_memory);
}

void LazyMemoryRegion::Release()
{
  if (m_memory)
  {
    vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(m_memory), m_size);
  }

  m_memory = nullptr;
  m_size = 0;
}
}  // namespace Common
