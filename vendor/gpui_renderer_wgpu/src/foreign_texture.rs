use anyhow::Result;
use gpui::ImageId;
use gpui_util::collections::FxHashMap;
use parking_lot::Mutex;
use std::sync::OnceLock;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u32)]
pub enum ForeignSurfaceKind {
    None = 0,
    LinuxDmaBuf = 1,
    MacIoSurface = 2,
    Win32Handle = 3,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct ForeignTextureDescriptor {
    pub kind: ForeignSurfaceKind,
    pub width: u32,
    pub height: u32,
    pub format: u32,
    pub stride: u32,
    pub offset: u64,
    pub modifier: u64,
    pub native_handle: i64,
    pub sync_handle: i64,
    pub generation: u64,
}

fn registry() -> &'static Mutex<FxHashMap<ImageId, ForeignTextureDescriptor>> {
    static REGISTRY: OnceLock<Mutex<FxHashMap<ImageId, ForeignTextureDescriptor>>> =
        OnceLock::new();
    REGISTRY.get_or_init(|| Mutex::new(FxHashMap::default()))
}

pub fn register_foreign_texture(image_id: ImageId, desc: ForeignTextureDescriptor) {
    registry().lock().insert(image_id, desc);
}

pub fn unregister_foreign_texture(image_id: ImageId) {
    registry().lock().remove(&image_id);
}

pub fn get_foreign_texture(image_id: ImageId) -> Option<ForeignTextureDescriptor> {
    registry().lock().get(&image_id).copied()
}

pub fn clear_foreign_textures() {
    registry().lock().clear();
}

#[cfg(target_os = "linux")]
pub(crate) fn create_device_with_external_memory(
    adapter: &wgpu::Adapter,
    device_desc: &wgpu::DeviceDescriptor<'_>,
) -> Option<Result<(wgpu::Device, wgpu::Queue)>> {
    use ash::vk;
    use std::ffi::CStr;

    let hal_adapter = unsafe { adapter.as_hal::<wgpu::hal::api::Vulkan>() }?;
    let raw_phys = hal_adapter.raw_physical_device();
    let raw_instance = hal_adapter.shared_instance().raw_instance();

    let ext_props = match unsafe { raw_instance.enumerate_device_extension_properties(raw_phys) } {
        Ok(props) => props,
        Err(_) => return None,
    };
    let has_ext = |target: &CStr| {
        ext_props.iter().any(|p| {
            let name = unsafe { CStr::from_ptr(p.extension_name.as_ptr()) };
            name == target
        })
    };

    let want_mem_fd = vk::KHR_EXTERNAL_MEMORY_FD_NAME;
    let want_dmabuf = vk::EXT_EXTERNAL_MEMORY_DMA_BUF_NAME;
    let want_sem_fd = vk::KHR_EXTERNAL_SEMAPHORE_FD_NAME;
    let enable_dmabuf = has_ext(want_mem_fd) && has_ext(want_dmabuf);
    let enable_sem_fd = has_ext(want_sem_fd);
    if !enable_dmabuf && !enable_sem_fd {
        return None;
    }

    let open_result = unsafe {
        hal_adapter.open_with_callback(
            device_desc.required_features,
            &device_desc.required_limits,
            &device_desc.memory_hints,
            Some(Box::new(move |args| {
                if enable_dmabuf {
                    if !args.extensions.contains(&want_mem_fd) {
                        args.extensions.push(want_mem_fd);
                    }
                    if !args.extensions.contains(&want_dmabuf) {
                        args.extensions.push(want_dmabuf);
                    }
                }
                if enable_sem_fd && !args.extensions.contains(&want_sem_fd) {
                    args.extensions.push(want_sem_fd);
                }
            })),
        )
    };
    let open_device = match open_result {
        Ok(dev) => dev,
        Err(err) => return Some(Err(anyhow::anyhow!("Failed to open Vulkan hal device: {err:?}"))),
    };

    let created = unsafe {
        adapter.create_device_from_hal::<wgpu::hal::api::Vulkan>(open_device, device_desc)
    };
    Some(created.map_err(|err| anyhow::anyhow!("Failed to wrap Vulkan hal device: {err}")))
}

#[cfg(target_os = "linux")]
pub(crate) fn import_foreign_texture(
    device: &wgpu::Device,
    desc: &ForeignTextureDescriptor,
) -> Result<(wgpu::Texture, wgpu::TextureView)> {
    use ash::vk;

    if desc.kind != ForeignSurfaceKind::LinuxDmaBuf {
        anyhow::bail!("unsupported foreign surface kind {:?} on Linux", desc.kind);
    }
    if desc.width == 0 || desc.height == 0 || desc.native_handle < 0 {
        anyhow::bail!("invalid DMA-BUF foreign texture descriptor");
    }

    let dup_fd = unsafe { libc::dup(desc.native_handle as libc::c_int) };
    if dup_fd < 0 {
        anyhow::bail!("dup failed for DMA-BUF fd {}", desc.native_handle);
    }

    let hal_device = unsafe { device.as_hal::<wgpu::hal::api::Vulkan>() }
        .ok_or_else(|| {
            unsafe { libc::close(dup_fd) };
            anyhow::anyhow!("wgpu device is not backed by Vulkan")
        })?;

    let raw_dev = hal_device.raw_device().clone();
    let raw_phys = hal_device.raw_physical_device();
    let raw_instance = hal_device.shared_instance().raw_instance();

    let mut ext_img_info = vk::ExternalMemoryImageCreateInfo::default()
        .handle_types(vk::ExternalMemoryHandleTypeFlags::DMA_BUF_EXT);

    let vk_format = vk::Format::B8G8R8A8_UNORM;
    let img_ci = vk::ImageCreateInfo::default()
        .push_next(&mut ext_img_info)
        .image_type(vk::ImageType::TYPE_2D)
        .format(vk_format)
        .extent(vk::Extent3D {
            width: desc.width,
            height: desc.height,
            depth: 1,
        })
        .mip_levels(1)
        .array_layers(1)
        .samples(vk::SampleCountFlags::TYPE_1)
        .tiling(vk::ImageTiling::LINEAR)
        .usage(
            vk::ImageUsageFlags::SAMPLED
                | vk::ImageUsageFlags::TRANSFER_SRC
                | vk::ImageUsageFlags::TRANSFER_DST,
        )
        .sharing_mode(vk::SharingMode::EXCLUSIVE)
        .initial_layout(vk::ImageLayout::UNDEFINED);

    let vk_image = match unsafe { raw_dev.create_image(&img_ci, None) } {
        Ok(img) => img,
        Err(err) => {
            unsafe { libc::close(dup_fd) };
            anyhow::bail!("vkCreateImage for DMA-BUF import failed: {err:?}");
        }
    };

    let mem_req = unsafe { raw_dev.get_image_memory_requirements(vk_image) };
    let mem_props = unsafe { raw_instance.get_physical_device_memory_properties(raw_phys) };
    let mem_type_index = (0..mem_props.memory_type_count)
        .find(|&i| {
            (mem_req.memory_type_bits & (1u32 << i)) != 0
                && mem_props.memory_types[i as usize]
                    .property_flags
                    .contains(vk::MemoryPropertyFlags::DEVICE_LOCAL)
        })
        .or_else(|| (0..mem_props.memory_type_count).find(|&i| (mem_req.memory_type_bits & (1u32 << i)) != 0));

    let Some(mem_type_index) = mem_type_index else {
        unsafe {
            raw_dev.destroy_image(vk_image, None);
            libc::close(dup_fd);
        }
        anyhow::bail!("no compatible memory type found for DMA-BUF import");
    };

    let mut import_fd_info = vk::ImportMemoryFdInfoKHR::default()
        .handle_type(vk::ExternalMemoryHandleTypeFlags::DMA_BUF_EXT)
        .fd(dup_fd);
    let mut dedicated_info = vk::MemoryDedicatedAllocateInfo::default().image(vk_image);
    let alloc_info = vk::MemoryAllocateInfo::default()
        .push_next(&mut dedicated_info)
        .push_next(&mut import_fd_info)
        .allocation_size(mem_req.size)
        .memory_type_index(mem_type_index);

    let vk_memory = match unsafe { raw_dev.allocate_memory(&alloc_info, None) } {
        Ok(mem) => mem,
        Err(err) => {
            unsafe {
                raw_dev.destroy_image(vk_image, None);
                libc::close(dup_fd);
            }
            anyhow::bail!("vkAllocateMemory for DMA-BUF import failed: {err:?}");
        }
    };

    if let Err(err) = unsafe { raw_dev.bind_image_memory(vk_image, vk_memory, desc.offset) } {
        unsafe {
            raw_dev.free_memory(vk_memory, None);
            raw_dev.destroy_image(vk_image, None);
        }
        anyhow::bail!("vkBindImageMemory for DMA-BUF import failed: {err:?}");
    }

    let wgpu_format = wgpu::TextureFormat::Bgra8Unorm;
    let size = wgpu::Extent3d {
        width: desc.width,
        height: desc.height,
        depth_or_array_layers: 1,
    };
    let hal_desc = wgpu::hal::TextureDescriptor {
        label: Some("onora_foreign_dmabuf"),
        size,
        mip_level_count: 1,
        sample_count: 1,
        dimension: wgpu::TextureDimension::D2,
        format: wgpu_format,
        usage: wgpu::TextureUses::RESOURCE
            | wgpu::TextureUses::COPY_SRC
            | wgpu::TextureUses::COPY_DST,
        memory_flags: wgpu::hal::MemoryFlags::empty(),
        view_formats: Vec::new(),
        texture_binding_view_dimension: None,
    };
    let drop_dev = raw_dev.clone();
    let drop_cb: wgpu::hal::DropCallback = Box::new(move || unsafe {
        drop_dev.destroy_image(vk_image, None);
        drop_dev.free_memory(vk_memory, None);
    });
    let hal_texture = unsafe {
        hal_device.texture_from_raw(
            vk_image,
            &hal_desc,
            Some(drop_cb),
            wgpu::hal::vulkan::TextureMemory::External,
        )
    };
    let wgpu_desc = wgpu::TextureDescriptor {
        label: Some("onora_foreign_dmabuf"),
        size,
        mip_level_count: 1,
        sample_count: 1,
        dimension: wgpu::TextureDimension::D2,
        format: wgpu_format,
        usage: wgpu::TextureUsages::TEXTURE_BINDING
            | wgpu::TextureUsages::COPY_SRC
            | wgpu::TextureUsages::COPY_DST,
        view_formats: &[],
        texture_binding_view_dimension: None,
    };
    let texture = unsafe {
        device.create_texture_from_hal::<wgpu::hal::api::Vulkan>(
            hal_texture,
            &wgpu_desc,
            wgpu::TextureUses::RESOURCE,
            true,
        )
    };
    let view = texture.create_view(&wgpu::TextureViewDescriptor::default());
    Ok((texture, view))
}

#[cfg(not(target_os = "linux"))]
pub(crate) fn import_foreign_texture(
    _device: &wgpu::Device,
    desc: &ForeignTextureDescriptor,
) -> Result<(wgpu::Texture, wgpu::TextureView)> {
    anyhow::bail!("foreign texture import is not yet implemented for kind {:?}", desc.kind)
}
