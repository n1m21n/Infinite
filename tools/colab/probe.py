"""Can this machine run Infinite's 3D engine headless on its GPU? Answers in under a minute.

Paste into a Colab cell (GPU runtime) or run with python3. Prints the GPU, whether NVIDIA's Vulkan driver answers
without a screen, whether it has hardware ray query, and which renderer a headless OpenGL context gets.
Standard library only; it writes the two small driver files Colab leaves out.
"""
import ctypes as C
import glob
import json
import os
import subprocess

def sh(cmd):
    return subprocess.run(cmd, shell=True, capture_output=True, text=True).stdout.strip()

def nvidia_lib(name):
    for d in ("/usr/lib64-nvidia", "/usr/lib/x86_64-linux-gnu"):
        hits = sorted(glob.glob(d + "/" + name + ".so.*"))
        if hits:
            return d + "/" + name + ".so.0"
    return None

def write_driver_files():
    """Colab has NVIDIA's libraries but not the manifests that tell the Vulkan and EGL loaders about them."""
    egl = nvidia_lib("libEGL_nvidia")
    if not egl:
        return False
    for path, body in (
        ("/etc/vulkan/icd.d/nvidia_icd.json", {"file_format_version": "1.0.0", "ICD": {"library_path": egl, "api_version": "1.3.0"}}),
        ("/usr/share/glvnd/egl_vendor.d/10_nvidia.json", {"file_format_version": "1.0.0", "ICD": {"library_path": egl}}),
    ):
        if glob.glob(os.path.dirname(path) + "/*nvidia*"):
            continue
        try:
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w") as f:
                json.dump(body, f)
        except OSError as e:
            print("cannot write", path, e)
    return True

def vulkan():
    try:
        vk = C.CDLL("libvulkan.so.1")
    except OSError:
        sh("apt-get install -y -qq libvulkan1 >/dev/null 2>&1")
        vk = C.CDLL("libvulkan.so.1")

    class App(C.Structure):
        _fields_ = [("sType", C.c_int), ("pNext", C.c_void_p), ("name", C.c_char_p), ("ver", C.c_uint32),
                    ("engine", C.c_char_p), ("ever", C.c_uint32), ("api", C.c_uint32)]

    class Inst(C.Structure):
        _fields_ = [("sType", C.c_int), ("pNext", C.c_void_p), ("flags", C.c_uint32), ("app", C.POINTER(App)),
                    ("nl", C.c_uint32), ("layers", C.c_void_p), ("ne", C.c_uint32), ("exts", C.c_void_p)]

    app = App(0, None, b"probe", 1, b"probe", 1, (1 << 22) | (3 << 12))
    info = Inst(1, None, 0, C.pointer(app), 0, None, 0, None)
    inst = C.c_void_p()
    r = vk.vkCreateInstance(C.byref(info), None, C.byref(inst))
    if r != 0:
        print("Vulkan: no instance (VkResult %d)" % r)
        return []
    n = C.c_uint32()
    vk.vkEnumeratePhysicalDevices(inst, C.byref(n), None)
    devs = (C.c_void_p * n.value)()
    vk.vkEnumeratePhysicalDevices(inst, C.byref(n), devs)
    out = []
    for d in devs:
        d = C.c_void_p(d)
        props = C.create_string_buffer(4096)
        vk.vkGetPhysicalDeviceProperties(d, props)
        api, driver, vendor, _, kind = (C.c_uint32 * 5).from_buffer(props)
        name = C.string_at(C.addressof(props) + 20).decode()
        ne = C.c_uint32()
        vk.vkEnumerateDeviceExtensionProperties(d, None, C.byref(ne), None)
        ext = C.create_string_buffer(260 * ne.value)
        vk.vkEnumerateDeviceExtensionProperties(d, None, C.byref(ne), ext)
        names = {C.string_at(C.addressof(ext) + 260 * i).decode() for i in range(ne.value)}
        rq = {"VK_KHR_ray_query", "VK_KHR_acceleration_structure", "VK_KHR_deferred_host_operations"} <= names
        out.append((name, "%d.%d" % (api >> 22, (api >> 12) & 1023), kind, rq))
    return out

def opengl():
    """The renderer name of a headless EGL context on the NVIDIA device (or whatever EGL gives first)."""
    egl = C.CDLL("libEGL.so.1")
    egl.eglGetProcAddress.restype = C.c_void_p
    egl.eglGetProcAddress.argtypes = [C.c_char_p]

    def fn(name, res, *args):
        p = egl.eglGetProcAddress(name.encode())
        return C.CFUNCTYPE(res, *args)(p) if p else None

    query = fn("eglQueryDevicesEXT", C.c_uint, C.c_int, C.POINTER(C.c_void_p), C.POINTER(C.c_int))
    text = fn("eglQueryDeviceStringEXT", C.c_char_p, C.c_void_p, C.c_int)
    display = fn("eglGetPlatformDisplayEXT", C.c_void_p, C.c_uint, C.c_void_p, C.c_void_p)
    if not (query and text and display):
        return "no EGL device support"
    devs = (C.c_void_p * 16)()
    n = C.c_int()
    query(16, devs, C.byref(n))
    order = sorted(range(n.value), key=lambda i: b"EGL_NV_device" not in (text(devs[i], 0x3055) or b""))
    for i in order:
        d = display(0x313F, devs[i], None)
        egl.eglInitialize.argtypes = [C.c_void_p, C.c_void_p, C.c_void_p]
        if not d or not egl.eglInitialize(d, None, None):
            continue
        egl.eglBindAPI(0x30A2)
        want = (C.c_int * 5)(0x3040, 0x0008, 0x3033, 0, 0x3038)
        cfg = C.c_void_p()
        found = C.c_int()
        egl.eglChooseConfig.argtypes = [C.c_void_p, C.c_void_p, C.c_void_p, C.c_int, C.c_void_p]
        if not egl.eglChooseConfig(d, want, C.byref(cfg), 1, C.byref(found)) or not found.value:
            continue
        ver = (C.c_int * 7)(0x3098, 3, 0x30FB, 3, 0x30FD, 1, 0x3038)
        egl.eglCreateContext.restype = C.c_void_p
        egl.eglCreateContext.argtypes = [C.c_void_p] * 4
        ctx = egl.eglCreateContext(d, cfg, None, ver)
        egl.eglMakeCurrent.argtypes = [C.c_void_p] * 4
        if not ctx or not egl.eglMakeCurrent(d, None, None, ctx):
            continue
        get = fn("glGetString", C.c_char_p, C.c_uint)
        return get(0x1F01).decode() if get else "a context, renderer unknown"
    return "no headless OpenGL 3.3 context"

def main():
    print("GPU:", sh("nvidia-smi --query-gpu=name,driver_version,memory.total --format=csv,noheader") or "no nvidia-smi (pick a GPU runtime)")
    write_driver_files()
    found = vulkan()
    for name, api, kind, rq in found:
        print("Vulkan %s device: %s (%s), ray query %s" % (api, name, {1: "integrated", 2: "discrete", 4: "CPU"}.get(kind, "other"), "YES" if rq else "no"))
    try:
        print("OpenGL:", opengl())
    except Exception as e:
        print("OpenGL: failed:", e)
    gpu = [d for d in found if d[2] == 2]
    print("VERDICT:", "GPU ray tracing works here" if gpu and gpu[0][3] else
          "GPU Vulkan works, without ray query (the slower path)" if gpu else "no GPU Vulkan here")

if __name__ == "__main__":
    main()
