#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <linux/udmabuf.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <inttypes.h>
#include <vulkan/vulkan.h>

enum { MiB = 1024 * 1024, Bytes = 320 * MiB, Guard = 65536, Rounds = 5, FileBytes = Bytes + 2 * Guard };

static void check(VkResult result, const char *what) {
    if (result != VK_SUCCESS) {
        fprintf(stderr, "%s: VkResult %d\n", what, result);
        exit(1);
    }
}

static void require(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "%s\n", what);
        exit(2);
    }
}

typedef struct {
    VkBuffer buffer;
    VkDeviceMemory memory;
    uint32_t *mapped;
} OwnedBuffer;

static OwnedBuffer make_buffer(VkDevice device, const VkPhysicalDeviceMemoryProperties *properties,
                               VkBufferUsageFlags usage, VkMemoryPropertyFlags required,
                               VkMemoryPropertyFlags forbidden) {
    OwnedBuffer owned = {0};
    const VkBufferCreateInfo create = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = Bytes, .usage = usage,
    };
    check(vkCreateBuffer(device, &create, NULL, &owned.buffer), "create benchmark buffer");
    VkMemoryRequirements needs;
    vkGetBufferMemoryRequirements(device, owned.buffer, &needs);
    uint32_t type = 0;
    for (; type < properties->memoryTypeCount; ++type) {
        VkMemoryPropertyFlags flags = properties->memoryTypes[type].propertyFlags;
        if ((needs.memoryTypeBits & (UINT32_C(1) << type)) &&
            (flags & required) == required && (flags & forbidden) == 0) break;
    }
    require(type < properties->memoryTypeCount, "no matching Vulkan memory type");
    const VkMemoryAllocateInfo allocate = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = needs.size, .memoryTypeIndex = type,
    };
    check(vkAllocateMemory(device, &allocate, NULL, &owned.memory), "allocate benchmark buffer");
    check(vkBindBufferMemory(device, owned.buffer, owned.memory, 0), "bind benchmark buffer");
    if (required & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) {
        void *mapped = NULL;
        check(vkMapMemory(device, owned.memory, 0, Bytes, 0, &mapped), "map benchmark buffer");
        owned.mapped = mapped;
    }
    return owned;
}

static void free_buffer(VkDevice device, OwnedBuffer owned) {
    if (owned.mapped != NULL) vkUnmapMemory(device, owned.memory);
    vkDestroyBuffer(device, owned.buffer, NULL);
    vkFreeMemory(device, owned.memory, NULL);
}

static void sync_dma_buf(int fd, uint64_t flags) {
    struct dma_buf_sync sync = {.flags = flags | DMA_BUF_SYNC_WRITE};
    int status;
    do {
        status = ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync);
    } while (status < 0 && (errno == EINTR || errno == EAGAIN));
    require(status == 0, "DMA-BUF CPU synchronization failed");
}

static void transfer_barrier(VkCommandBuffer command, VkPipelineStageFlags next, VkAccessFlags access) {
    const VkMemoryBarrier barrier = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = access,
    };
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, next, 0, 1, &barrier, 0, NULL, 0, NULL);
}

static uint64_t time_ns(void) {
    struct timespec ts;
    require(clock_gettime(CLOCK_MONOTONIC_RAW, &ts) == 0, "read monotonic clock");
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

static uint64_t submit_and_wait(VkDevice device, VkQueue queue, VkFence fence, VkCommandBuffer command) {
    const VkSubmitInfo submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &command,
    };
    check(vkQueueSubmit(queue, 1, &submit, fence), "submit benchmark commands");
    check(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_C(2000000000)), "wait for benchmark commands");
    const uint64_t complete = time_ns();
    check(vkResetFences(device, 1, &fence), "reset benchmark fence");
    return complete;
}

static uint32_t pattern(uint32_t seed, size_t index) {
    return (seed + (uint32_t)index) * UINT32_C(0x9e3779b9);
}

int main(void) {
    const uint64_t memfd_start = time_ns();
    int file = memfd_create("host-import-copy-latency", MFD_ALLOW_SEALING | MFD_CLOEXEC);
    if (file < 0 || ftruncate(file, FileBytes) ||
        fcntl(file, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW)) {
        perror("sealed memfd"); return 1;
    }
    const uint64_t export_start = time_ns();
    int exporter = open("/dev/udmabuf", O_RDWR | O_CLOEXEC);
    struct udmabuf_create export_info = { .memfd = file, .flags = UDMABUF_FLAGS_CLOEXEC, .offset = Guard, .size = Bytes };
    int dma = exporter < 0 ? -1 : ioctl(exporter, UDMABUF_CREATE, &export_info);
    if (dma < 0) {
        const int saved_errno = errno;
        perror("udmabuf export");
        if (exporter >= 0 && saved_errno == EINVAL) {
            fprintf(stderr,
                    "hint: check /sys/module/udmabuf/parameters/size_limit_mb (default 64 MiB; benchmark requests %d MiB)\n",
                    Bytes / MiB);
        }
        return 1;
    }
    close(exporter);
    const uint64_t map_start = time_ns();
    int dma_sync = dup(dma);
    require(dma_sync >= 0, "could not retain a DMA-BUF descriptor for CPU synchronization");
    uint32_t *imported_cpu = mmap(NULL, Bytes, PROT_READ | PROT_WRITE, MAP_SHARED, dma_sync, 0);
    require(imported_cpu != MAP_FAILED, "could not map the exported DMA-BUF");
    const uint64_t map_ns = time_ns() - map_start;

    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 };
    VkInstanceCreateInfo instance_info = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    VkInstance instance;
    check(vkCreateInstance(&instance_info, NULL, &instance), "create instance");
    uint32_t device_count = 1;
    VkPhysicalDevice physical;
    VkResult listed = vkEnumeratePhysicalDevices(instance, &device_count, &physical);
    require(device_count == 1 && (listed == VK_SUCCESS || listed == VK_INCOMPLETE), "no physical device");
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(physical, &props);
    fprintf(stderr, "Vulkan device %s\n", props.deviceName);
    VkPhysicalDeviceExternalBufferInfo external_info = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_BUFFER_INFO,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
    };
    VkExternalBufferProperties support = { .sType = VK_STRUCTURE_TYPE_EXTERNAL_BUFFER_PROPERTIES };
    vkGetPhysicalDeviceExternalBufferProperties(physical, &external_info, &support);
    require(support.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT,
            "DMA-BUF import unsupported for a storage buffer");
    uint32_t queue_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &queue_count, NULL);
    require(queue_count > 0, "no queue family");
    VkQueueFamilyProperties *queues = calloc(queue_count, sizeof(*queues));
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &queue_count, queues);
    uint32_t family = 0;
    while (family < queue_count && !(queues[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) family++;
    require(family < queue_count, "no graphics queue");
    free(queues);
    float priority = 0;
    VkDeviceQueueCreateInfo queue_info = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = family,
        .queueCount = 1, .pQueuePriorities = &priority,
    };
    const char *extensions[] = {VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME, VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME};
    VkPhysicalDeviceBufferDeviceAddressFeatures bda = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES, .bufferDeviceAddress = VK_TRUE,
    };
    VkDeviceCreateInfo device_info = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &bda, .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &queue_info, .enabledExtensionCount = 2, .ppEnabledExtensionNames = extensions,
    };
    VkDevice device;
    check(vkCreateDevice(physical, &device_info, NULL, &device), "create device");
    const uint64_t vulkan_import_start = time_ns();
    VkExternalMemoryBufferCreateInfo external_buffer = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO, .handleTypes = external_info.handleType,
    };
    VkBufferCreateInfo buffer_info = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .pNext = &external_buffer,
        .size = Bytes, .usage = external_info.usage,
    };
    VkBuffer buffer;
    check(vkCreateBuffer(device, &buffer_info, NULL, &buffer), "create buffer");
    VkMemoryRequirements needs;
    vkGetBufferMemoryRequirements(device, buffer, &needs);
    PFN_vkGetMemoryFdPropertiesKHR fd_properties =
        (PFN_vkGetMemoryFdPropertiesKHR)vkGetDeviceProcAddr(device, "vkGetMemoryFdPropertiesKHR");
    require(fd_properties != NULL, "vkGetMemoryFdPropertiesKHR unavailable");
    VkMemoryFdPropertiesKHR fd_info = { .sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR };
    check(fd_properties(device, external_info.handleType, dma, &fd_info), "query DMA-BUF memory type");
    uint32_t bits = fd_info.memoryTypeBits & needs.memoryTypeBits;
    require(bits && needs.size == Bytes, "no suitable memory type or incompatible size");
    const bool dedicated =
        (support.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT) != 0;
    VkImportMemoryFdInfoKHR import_info = {
        .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR, .handleType = external_info.handleType, .fd = dma,
    };
    VkMemoryDedicatedAllocateInfo dedicated_info = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .pNext = &import_info, .buffer = buffer,
    };
    VkMemoryAllocateFlagsInfo flags = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
        .pNext = dedicated ? (const void *)&dedicated_info : (const void *)&import_info,
        .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT,
    };
    VkMemoryAllocateInfo allocate = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &flags,
        .allocationSize = needs.size, .memoryTypeIndex = (uint32_t)__builtin_ctz(bits),
    };
    VkDeviceMemory memory;
    check(vkAllocateMemory(device, &allocate, NULL, &memory), "import DMA-BUF");
    check(vkBindBufferMemory(device, buffer, memory, 0), "bind DMA-BUF");

    VkBufferDeviceAddressInfo address_info = { .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = buffer };
    require(vkGetBufferDeviceAddress(device, &address_info) != 0, "buffer device address is zero");
    const uint64_t vulkan_import_ns = time_ns() - vulkan_import_start;

    VkPhysicalDeviceMemoryProperties properties;
    vkGetPhysicalDeviceMemoryProperties(physical, &properties);
    const VkMemoryPropertyFlags host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    const VkMemoryPropertyFlags vram = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    const VkBufferUsageFlags transfer = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    const uint64_t staging_start = time_ns();
    OwnedBuffer staging = make_buffer(device, &properties, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, host, vram);
    fprintf(stderr, "setup_bytes=%d memfd_prepare_ns=%" PRIu64 " dma_export_ns=%" PRIu64
                    " cpu_map_ns=%" PRIu64 " vulkan_import_ns=%" PRIu64 " staging_buffer_ns=%" PRIu64 "\n",
            Bytes, export_start - memfd_start, map_start - export_start, map_ns,
            vulkan_import_ns, time_ns() - staging_start);
    OwnedBuffer sink = make_buffer(device, &properties, transfer, vram, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    OwnedBuffer readback = make_buffer(device, &properties, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                      host | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, vram);

    const VkCommandPoolCreateInfo pool_info = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = family};
    VkCommandPool pool;
    check(vkCreateCommandPool(device, &pool_info, NULL, &pool), "create command pool");
    const VkCommandBufferAllocateInfo command_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 2,
    };
    VkCommandBuffer commands[2];
    check(vkAllocateCommandBuffers(device, &command_info, commands), "allocate command buffers");
    const VkCommandBuffer work = commands[0], verify = commands[1];
    const VkCommandBufferBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    const VkFenceCreateInfo fence_info = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence;
    check(vkCreateFence(device, &fence_info, NULL, &fence), "create fence");
    VkQueue queue;
    vkGetDeviceQueue(device, family, 0, &queue);

    const unsigned sizes[] = {65536, 8 * MiB, 64 * MiB, 256 * MiB, Bytes};
    uint32_t next_seed = UINT32_C(0x19e315);
    puts("round,bytes,mode,sample,phase,cpu_prepare_ns,submit_to_fence_ns");
    for (unsigned round = 0; round < Rounds; ++round) {
        for (size_t size_id = 0; size_id < sizeof(sizes) / sizeof(*sizes); ++size_id) {
            const unsigned bytes = sizes[size_id];
            const unsigned samples = bytes <= 8 * MiB ? 4 : 1;
            for (unsigned arm = 0; arm < 2; ++arm) {
                const bool imported = (arm + round) % 2 == 0;
                const VkBuffer input = imported ? buffer : staging.buffer;
                uint32_t *const words = imported ? imported_cpu : staging.mapped;
                const VkBufferCopy copy = {.size = bytes};
                check(vkResetCommandPool(device, pool, 0), "reset benchmark command buffers");
                check(vkBeginCommandBuffer(work, &begin), "begin benchmark commands");
                vkCmdCopyBuffer(work, input, sink.buffer, 1, &copy);
                check(vkEndCommandBuffer(work), "end benchmark commands");

                check(vkBeginCommandBuffer(verify, &begin), "begin verification commands");
                transfer_barrier(verify, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                vkCmdCopyBuffer(verify, sink.buffer, readback.buffer, 1, &copy);
                transfer_barrier(verify, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
                check(vkEndCommandBuffer(verify), "end verification commands");

                for (unsigned sample = 0; sample <= samples; ++sample) {
                    const uint32_t seed = next_seed++;
                    const size_t count = bytes / sizeof(*words);
                    const uint64_t prepare_start = time_ns();
                    if (imported) sync_dma_buf(dma_sync, DMA_BUF_SYNC_START);
                    for (size_t i = 0; i < count; ++i) words[i] = pattern(seed, i);
                    if (imported) sync_dma_buf(dma_sync, DMA_BUF_SYNC_END);
                    const uint64_t submit_start = time_ns();
                    const uint64_t complete = submit_and_wait(device, queue, fence, work);
                    submit_and_wait(device, queue, fence, verify);
                    for (size_t i = 0; i < count; ++i) {
                        require(readback.mapped[i] == pattern(seed, i), "copied range differs from CPU input");
                    }
                    printf("%u,%u,%s,%u,%s,%" PRIu64 ",%" PRIu64 "\n", round + 1, bytes,
                           imported ? "imported" : "staged", sample, sample == 0 ? "warmup" : "timed",
                           submit_start - prepare_start, complete - submit_start);
                }
            }
        }
    }

    vkDestroyFence(device, fence, NULL);
    vkDestroyCommandPool(device, pool, NULL);
    free_buffer(device, readback);
    free_buffer(device, sink);
    free_buffer(device, staging);
    vkDestroyBuffer(device, buffer, NULL);
    vkFreeMemory(device, memory, NULL);
    vkDestroyDevice(device, NULL);
    vkDestroyInstance(instance, NULL);
    munmap(imported_cpu, Bytes);
    close(dma_sync);
    close(file);
    return 0;
}
