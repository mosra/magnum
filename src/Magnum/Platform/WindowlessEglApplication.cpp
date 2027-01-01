/*
    This file is part of Magnum.

    Copyright © 2010, 2011, 2012, 2013, 2014, 2015, 2016, 2017, 2018, 2019,
                2020, 2021, 2022, 2023, 2024, 2025, 2026
              Vladimír Vondruš <mosra@centrum.cz>
    Copyright © 2020, 2021 Erik Wijmans <etw@gatech.edu>
    Copyright © 2021 Konstantinos Chatzilygeroudis <costashatz@gmail.com>

    Permission is hereby granted, free of charge, to any person obtaining a
    copy of this software and associated documentation files (the "Software"),
    to deal in the Software without restriction, including without limitation
    the rights to use, copy, modify, merge, publish, distribute, sublicense,
    and/or sell copies of the Software, and to permit persons to whom the
    Software is furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included
    in all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
    THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
    FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
    DEALINGS IN THE SOFTWARE.
*/

#include "WindowlessEglApplication.h"

#include <cstring> /** @todo used by extensionSupported(), clean up */
#include <Corrade/Containers/ScopeGuard.h>
#include <Corrade/Utility/Arguments.h>
#include <Corrade/Utility/Assert.h>
#include <Corrade/Utility/Debug.h>
#include <Corrade/Utility/DebugStl.h>

#include "Magnum/GL/Version.h"

#include "Implementation/Egl.h"

/* ANGLE's EGL on Windows needs an actual window */
/** @todo investigate if this is still needed */
#ifdef CORRADE_TARGET_WINDOWS
#define WIN32_LEAN_AND_MEAN 1
#define VC_EXTRALEAN
#include <windows.h>
#endif

/* None of this is in the Emscripten emulation layer, so no need to include
   that there */
#ifndef MAGNUM_TARGET_WEBGL
#include <Corrade/Containers/Array.h>

#ifndef EGL_EXT_device_base
typedef void *EGLDeviceEXT;
#endif

#ifndef EGL_NV_device_cuda
#define EGL_CUDA_DEVICE_NV 0x323A
#endif

#ifndef EGL_EXT_platform_device
#define EGL_PLATFORM_DEVICE_EXT 0x313F
#endif

#ifndef EGL_VERSION_1_5
typedef intptr_t EGLAttrib;
#endif

#ifndef EGL_KHR_debug
#define EGL_DEBUG_MSG_WARN_KHR 0x33BB
#define EGL_DEBUG_MSG_INFO_KHR 0x33BC
typedef void* EGLObjectKHR;
typedef void* EGLLabelKHR;
typedef void (APIENTRY *EGLDEBUGPROCKHR)(EGLenum error, const char* command, EGLint messageType, EGLLabelKHR threadLabel, EGLLabelKHR objectLabel, const char* message);
#endif

#ifndef EGL_KHR_create_context_no_error
#define EGL_CONTEXT_OPENGL_NO_ERROR_KHR 0x31B3
#endif
#endif

namespace Magnum { namespace Platform {

using namespace Containers::Literals;

#ifndef MAGNUM_TARGET_WEBGL
namespace {

bool extensionSupported(const char* const extensions, Containers::ArrayView<const char> extension) {
    CORRADE_INTERNAL_ASSERT(extensions);
    const char* pos = std::strstr(extensions, extension.data());
    /* Extension is supported if its string is delimited by a space or end of
       the extension list. The extension.size() is the whole C array including
       a 0-terminator, so subtract 1 to look at one character after. */
    return pos && (pos[extension.size() - 1] == ' ' || pos[extension.size() - 1] == '\0');
}

}
#endif

WindowlessEglContext::WindowlessEglContext(const Configuration& configuration, GLContext* const magnumContext) {
    #ifdef CORRADE_TARGET_WINDOWS
    /*mutable*/ HWND window{};
    Containers::ScopeGuard destroyWindow{NoCreate};
    /*mutable*/ HDC deviceContext{};
    Containers::ScopeGuard releaseDeviceContext{NoCreate};
    #endif
    /*mutable*/ EGLDisplay display;
    Containers::ScopeGuard terminateDisplay{NoCreate};
    #ifndef MAGNUM_TARGET_WEBGL
    /* The user provided a shared context, use the associated display
       directly. We don't call eglInitialize() in this case either -- the
       context we share with already did that on the provided display */
    if(configuration.sharedContext() != EGL_NO_CONTEXT && configuration.sharedDisplay() != EGL_NO_DISPLAY) {
        display = configuration.sharedDisplay();
        _sharedContext = true;
    } else
    #endif
    /* Otherwise find the display and initialize EGL */
    {
        #ifndef MAGNUM_TARGET_WEBGL
        /* Display verbose log if specified either on command line or in
           Configuration but not if the command line overrides it to be quiet */
        const bool displayVerboseLog = ((configuration.flags() & Configuration::Flag::VerboseLog) && (!magnumContext || !(magnumContext->configurationFlags() & GL::Context::Configuration::Flag::QuietLog))) || (magnumContext && (magnumContext->configurationFlags() >= GL::Context::Configuration::Flag::VerboseLog));

        /* If relevant extensions are supported, try to find some display using
           those APIs, as that works reliably also when running headless. This
           would ideally use EGL 1.5 APIs but since we still want to support
           systems which either have old EGL headers or old EGL implementation,
           we'd need to have a code path for 1.4 *and* 1.5, plus do complicated
           version parsing from a string. Not feeling like doing that today,
           no. */
        const char* const extensions = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
        if(extensions &&
            /* eglQueryDevicesEXT(). NVidia exposes only EGL_EXT_device_base,
               which is an older version of EGL_EXT_device_enumeration before
               it got split to that and EGL_EXT_device_query, so test for both. */
            (extensionSupported(extensions, "EGL_EXT_device_enumeration") || extensionSupported(extensions, "EGL_EXT_device_base")) &&

            /* eglGetPlatformDisplayEXT() */
            extensionSupported(extensions, "EGL_EXT_platform_base") &&

            /* EGL_PLATFORM_DEVICE_EXT (FFS, why it has to be scattered over a
               thousand extensions?!). This is supported only since Mesa 19.2. */
            extensionSupported(extensions, "EGL_EXT_platform_device")
        ) {
            /* When libEGL_nvidia.so is present on a system w/o a NV GPU,
               eglQueryDevicesEXT() fails there with EGL_BAD_ALLOC, but that is
               never propagated to the glvnd wrapper. Enable debug output if
               --magnum-gpu-validation is enabled because otherwise it's
               fucking hard to discover what's to blame (lost > 3 hours
               already). See class docs for more info and a workaround. */
            if(extensionSupported(extensions, "EGL_KHR_debug") && magnumContext && (magnumContext->configurationFlags() & GL::Context::Configuration::Flag::GpuValidation)) {
                const auto eglDebugMessageControlKHR = reinterpret_cast<EGLint(*)(EGLDEBUGPROCKHR, const EGLAttrib*)>(eglGetProcAddress("eglDebugMessageControlKHR"));
                CORRADE_INTERNAL_ASSERT(eglDebugMessageControlKHR);
                const EGLAttrib debugAttribs[] = {
                    EGL_DEBUG_MSG_WARN_KHR, EGL_TRUE,
                    EGL_DEBUG_MSG_INFO_KHR, EGL_TRUE,
                    EGL_NONE
                };
                CORRADE_INTERNAL_ASSERT_OUTPUT(eglDebugMessageControlKHR([](EGLenum, const char* const command, EGLint, EGLLabelKHR, EGLLabelKHR, const char* message) {
                    Debug{} << command << Debug::nospace << "():" << Containers::StringView{message}.trimmedSuffix();
                }, debugAttribs) == EGL_SUCCESS);
            }

            EGLint count;
            const auto eglQueryDevicesEXT = reinterpret_cast<EGLBoolean(*)(EGLint, EGLDeviceEXT*, EGLint*)>(eglGetProcAddress("eglQueryDevicesEXT"));
            CORRADE_INTERNAL_ASSERT(eglQueryDevicesEXT);
            if(!eglQueryDevicesEXT(0, nullptr, &count)) {
                Error{} << "Platform::WindowlessEglContext: cannot query EGL devices:" << Implementation::eglErrorString(eglGetError());
                return;
            }

            if(!count) {
                Error e;
                e << "Platform::WindowlessEglContext: no EGL devices found, likely a driver issue";
                if(!magnumContext || !(magnumContext->configurationFlags() & GL::Context::Configuration::Flag::GpuValidation))
                    e << Debug::nospace << "; enable --magnum-gpu-validation to see additional info";
                return;
            }

            if(configuration.device() >= UnsignedInt(count)) {
                Error{} << "Platform::WindowlessEglContext: requested EGL device" << configuration.device() << "but found only" << count;
                return;
            }

            UnsignedInt selectedDevice;
            Containers::Array<EGLDeviceEXT> devices;

            /* Look for CUDA devices */
            if(configuration.cudaDevice() != ~UnsignedInt{}) {
                if(!(extensionSupported(extensions, "EGL_EXT_device_query") || extensionSupported(extensions, "EGL_EXT_device_base"))) {
                    Error e;
                    e << "Platform::WindowlessEglApplication: CUDA device selection requires EGL_EXT_device_query or EGL_EXT_device_base extensions";
                    return;
                }

                devices = Containers::Array<EGLDeviceEXT>{NoInit, std::size_t(count)};
                /* Assuming the same thing won't suddenly start failing when
                   called the second time */
                CORRADE_INTERNAL_ASSERT_OUTPUT(eglQueryDevicesEXT(devices.size(), devices.data(), &count));

                const auto eglQueryDeviceAttribEXT = reinterpret_cast<EGLBoolean (*)(EGLDeviceEXT, EGLint, EGLAttrib*)>(eglGetProcAddress("eglQueryDeviceAttribEXT"));
                const auto eglQueryDeviceStringEXT = reinterpret_cast<const char* (*)(EGLDeviceEXT, EGLint)>(eglGetProcAddress("eglQueryDeviceStringEXT"));
                CORRADE_INTERNAL_ASSERT(eglQueryDeviceAttribEXT && eglQueryDeviceStringEXT);

                /* Go through the EGL devices and find one that has the desired
                   CUDA device number */
                for(selectedDevice = 0; selectedDevice < UnsignedInt(count); ++selectedDevice) {
                    /* On NV driver 450.80.02, eglQueryDeviceAttribEXT()
                       segfaults when querying GPUs that the user does not have
                       access to (i.e. via cgroup). Instead, always call
                       eglQueryDeviceStringEXT() as that doesn't segfault and
                       sets an error that can be retrieved via eglGetError() to
                       see if the user has access to that device. On
                       well-behaved driver versions, eglQueryDeviceAttribEXT()
                       returns false instead of segfaulting. */
                    const char* const eglExtensions = eglQueryDeviceStringEXT(devices[selectedDevice], EGL_EXTENSIONS);
                    if(eglGetError() == EGL_BAD_DEVICE_EXT && !magnumContext->isDriverWorkaroundDisabled("nv-egl-crashy-query-device-attrib"_s))
                        continue;

                    if(displayVerboseLog)
                        Debug{} << "Platform::WindowlessEglApplication: eglQueryDeviceStringEXT(EGLDevice=" << Debug::nospace << selectedDevice << Debug::nospace << "):" << eglExtensions;

                    EGLAttrib cudaDeviceNumber;
                    if(eglQueryDeviceAttribEXT(devices[selectedDevice], EGL_CUDA_DEVICE_NV, &cudaDeviceNumber) && UnsignedInt(cudaDeviceNumber) == configuration.cudaDevice())
                        break;
                }

                /* None found */
                if(selectedDevice == UnsignedInt(count)) {
                    Error e;
                    e << "Platform::WindowlessEglContext: unable to find CUDA device" << configuration.cudaDevice() << "among" << count << "EGL devices in total";
                    return;
                }

                if(displayVerboseLog) {
                    Debug{} << "Platform::WindowlessEglApplication: found" << count << "EGL devices, choosing EGL device" << selectedDevice << "for CUDA device" << configuration.cudaDevice();
                }

            /* Otherwise just a normal EGL device */
            } else {
                /* Print the log *before* calling eglQueryDevices() again, as
                   the `count` gets overwritten by it */
                if(displayVerboseLog) {
                    Debug{} << "Platform::WindowlessEglApplication: found" << count << "EGL devices, choosing device" << configuration.device();
                }

                selectedDevice = configuration.device();
                devices = Containers::Array<EGLDeviceEXT>{NoInit, configuration.device() + 1};
                /* Assuming the same thing won't suddenly start failing when
                   called the second time */
                CORRADE_INTERNAL_ASSERT_OUTPUT(eglQueryDevicesEXT(configuration.device() + 1, devices.data(), &count));
            }

            const auto eglGetPlatformDisplayEXT = reinterpret_cast<EGLDisplay(*)(EGLenum, void*, const EGLint*)>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
            CORRADE_INTERNAL_ASSERT(eglGetPlatformDisplayEXT);
            if(!(display = eglGetPlatformDisplayEXT(EGL_PLATFORM_DEVICE_EXT, devices[selectedDevice], nullptr))) {
                Error{} << "Platform::WindowlessEglContext: cannot get platform display for a device:" << Implementation::eglErrorString(eglGetError());
                return;
            }
        } else
        /* Otherwise initialize the classic way. WebGL doesn't have any of the
           above, so no need to compile that at all. */
        #endif
        {
            #ifndef MAGNUM_TARGET_WEBGL
            if(configuration.device() != 0) {
                Error{} << "Platform::WindowlessEglContext: requested EGL device" << configuration.device() << "but EGL_EXT_platform_device is not supported and there's just the default one";
                return;
            }
            if(configuration.cudaDevice() != ~UnsignedInt{}) {
                Error{} << "Platform::WindowlessEglContext: requested CUDA device" << configuration.cudaDevice() << "but EGL_EXT_platform_device is not supported and CUDA device selection is not possible";
                return;
            }
            #endif

            /* ANGLE's EGL on Windows needs to get a display from an actual
               window. Elsewhere EGL_DEFAULT_DISPLAY is fine. */
            /** @todo investigate if this is still needed */
            #ifdef CORRADE_TARGET_WINDOWS
            /* Register the window class (if not yet done) */
            WNDCLASSW wc;
            if(!GetClassInfoW(GetModuleHandleW(nullptr), L"Magnum Windowless Application", &wc)) {
                wc = WNDCLASSW{
                    0,
                    DefWindowProcW,
                    0,
                    0,
                    GetModuleHandleW(nullptr),
                    nullptr,
                    nullptr,
                    HBRUSH(COLOR_BACKGROUND),
                    nullptr,
                    L"Magnum Windowless Application"
                };

                if(!RegisterClassW(&wc)) {
                    Error{} << "Platform::WindowlessEglContext: cannot create window class:" << GetLastError();
                    return;
                }
            }

            /* Create the window */
            window = CreateWindowW(wc.lpszClassName, L"Magnum Windowless Application",
                WS_OVERLAPPEDWINDOW, 0, 0, 32, 32, 0, 0, wc.hInstance, 0);
            if(!window) {
                Error() << "Platform::WindowlessEglContext: cannot create window:" << GetLastError();
                return;
            }
            destroyWindow = Containers::ScopeGuard{window, DestroyWindow};

            /* Initialize */
            deviceContext = GetDC(window);
            display = eglGetDisplay(deviceContext);
            releaseDeviceContext = Containers::ScopeGuard{[window, deviceContext]{
                ReleaseDC(window, deviceContext);
            }};
            #else
            if(!(display = eglGetDisplay(EGL_DEFAULT_DISPLAY))) {
                Error{} << "Platform::WindowlessEglContext: cannot get default EGL display:" << Implementation::eglErrorString(eglGetError());
                return;
            }
            #endif
        }

        if(!eglInitialize(display, nullptr, nullptr)) {
            Error{} << "Platform::WindowlessEglContext: cannot initialize EGL:" << Implementation::eglErrorString(eglGetError());
            return;
        }
        terminateDisplay = Containers::ScopeGuard{display, eglTerminate};
    }

    const EGLenum api =
        #ifndef MAGNUM_TARGET_GLES
        EGL_OPENGL_API
        #else
        EGL_OPENGL_ES_API
        #endif
        ;
    if(!eglBindAPI(api)) {
        Error{} << "Platform::WindowlessEglContext: cannot bind EGL API:" << Implementation::eglErrorString(eglGetError());
        return;
    }

    /* Choose EGL config */
    static const EGLint attribs[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        #ifndef MAGNUM_TARGET_GLES
        EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
        #elif defined(MAGNUM_TARGET_GLES2) || defined(CORRADE_TARGET_EMSCRIPTEN)
        /* Emscripten doesn't know about EGL_OPENGL_ES3_BIT_KHR for WebGL 2 and
           the whole thing is controlled only by EGL_CONTEXT_CLIENT_VERSION and
           the `-s USE_WEBGL2=1` flag anyway, so it doesn't matter that we ask
           for ES2 on WebGL 2 as well. */
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        #else
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
        #endif
        EGL_NONE
    };
    EGLConfig config;
    EGLint configCount;
    if(!eglChooseConfig(display, attribs, &config, 1, &configCount)) {
        Error{} << "Platform::WindowlessEglContext: cannot get EGL visual config:" << Implementation::eglErrorString(eglGetError());
        return;
    }

    if(!configCount) {
        Error{} << "Platform::WindowlessEglContext: no matching EGL visual config available";
        return;
    }

    #ifndef MAGNUM_TARGET_WEBGL
    /* Request debug context if GpuValidation is enabled either via the
       configuration or via command-line */
    Configuration::Flags flags = configuration.flags();
    if((flags & Configuration::Flag::GpuValidation) || (magnumContext && magnumContext->configurationFlags() & GL::Context::Configuration::Flag::GpuValidation))
        flags |= Configuration::Flag::Debug;
    else if((flags & Configuration::Flag::GpuValidationNoError) || (magnumContext && magnumContext->configurationFlags() & GL::Context::Configuration::Flag::GpuValidationNoError))
        flags |= Configuration::Flag::NoError;
    #endif

    /** @todo needs a growable DynamicArray with disabled alloc or somesuch */
    EGLint attributes[7] = {
        EGL_CONTEXT_CLIENT_VERSION,
            #ifdef MAGNUM_TARGET_GLES
            #if defined(MAGNUM_TARGET_GLES2) || (defined(CORRADE_TARGET_EMSCRIPTEN) && __EMSCRIPTEN_MAJOR__*10000 + __EMSCRIPTEN_MINOR__*100 + __EMSCRIPTEN_TINY__ < 13824)
            /* Emscripten before 1.38.24 doesn't know about version 3 for WebGL
               2 and the whole thing is controlled by -s USE_WEBGL2=1 flag
               anyway, so it doesn't matter that we ask for ES2 on WebGL 2 as
               well. https://github.com/emscripten-core/emscripten/pull/7858 */
            2,
            #else
            3,
            #endif
            #else
            3,
            #endif

        /* The rest is added optionally */
        EGL_NONE, EGL_NONE, /* EGL_CONTEXT_OPENGL_NO_ERROR_KHR */
        EGL_NONE, EGL_NONE, /* EGL_CONTEXT_FLAGS_KHR, need to be last */
        EGL_NONE
    };

    #ifndef MAGNUM_TARGET_WEBGL
    std::size_t nextAttribute = 2;
    CORRADE_INTERNAL_ASSERT(attributes[nextAttribute] == EGL_NONE);

    if(flags & Configuration::Flag::NoError) {
        attributes[nextAttribute++] = EGL_CONTEXT_OPENGL_NO_ERROR_KHR;
        attributes[nextAttribute++] = true;
    }

    /* Context flags need to be last because we're zeroing this out for
       SwiftShader (see below). Also mask out the upper 32bits used for other
       flags. */
    attributes[nextAttribute++] = EGL_CONTEXT_FLAGS_KHR;
    attributes[nextAttribute++] = EGLint(UnsignedLong(flags) & 0xffffffffu);

    CORRADE_INTERNAL_ASSERT(nextAttribute < Containers::arraySize(attributes));

    #ifdef MAGNUM_TARGET_GLES
    const Containers::StringView version = eglQueryString(display, EGL_VERSION);

    /* SwiftShader 3.3.0.1 blows up on encountering EGL_CONTEXT_FLAGS_KHR with
       a zero value, so erase these. It also doesn't handle them as correct
       flags, but instead checks for the whole value, so a combination won't
       work either: https://github.com/google/swiftshader/blob/5fb5e817a20d3e60f29f7338493f922b5ac9d7c4/src/OpenGL/libEGL/libEGL.cpp#L794-L8104

       Interestingly, on Android Emulator SwiftShader 4.0 this workaround isn't
       needed, so we don't need to use the isSwiftShader variable (from below)
       in this case. */
    if(!(UnsignedLong(flags) & 0xffffffffu) && version.contains("SwiftShader"_s) && (!magnumContext || !magnumContext->isDriverWorkaroundDisabled("swiftshader-no-empty-egl-context-flags"_s))) {
        auto& contextFlags = attributes[nextAttribute - 2];
        CORRADE_INTERNAL_ASSERT(contextFlags == EGL_CONTEXT_FLAGS_KHR);
        contextFlags = EGL_NONE;
    }
    #endif
    #endif

    #ifdef MAGNUM_TARGET_WEBGL
    static_cast<void>(configuration);
    static_cast<void>(magnumContext);
    #endif

    #ifndef MAGNUM_TARGET_GLES
    /*mutable*/
    #else
    const
    #endif
    EGLContext context = eglCreateContext(display, config,
        #ifndef MAGNUM_TARGET_WEBGL
        configuration.sharedContext(),
        #else
        EGL_NO_CONTEXT,
        #endif
        attributes);

    #ifndef MAGNUM_TARGET_GLES
    /* Fall back to (forward compatible) GL 2.1 if core context creation fails */
    if(!context) {
        Warning{} << "Platform::WindowlessEglContext: cannot create core context, falling back to compatibility context:" << Implementation::eglErrorString(eglGetError());

        /** @todo duplicated three times, do better */
        EGLint fallbackAttributes[5] = {
            /* Discard the ForwardCompatible flag for the fallback. Having it
               set makes the fallback context creation fail on Mesa's Zink
               (which is just 2.1) and I assume on others as well.

               Also mask out the upper 32bits used for other flags. */
            EGL_CONTEXT_FLAGS_KHR, EGLint(UnsignedLong(flags & ~Configuration::Flag::ForwardCompatible) & 0xffffffffu),

            /* The rest is added dynamically */
            EGL_NONE, EGL_NONE, /* EGL_CONTEXT_OPENGL_NO_ERROR_KHR */
            EGL_NONE
        };

        std::size_t nextFallbackAttribute = 2;
        CORRADE_INTERNAL_ASSERT(fallbackAttributes[nextFallbackAttribute] == EGL_NONE);

        if(flags & Configuration::Flag::NoError) {
            fallbackAttributes[nextFallbackAttribute++] = EGL_CONTEXT_OPENGL_NO_ERROR_KHR;
            fallbackAttributes[nextFallbackAttribute++] = true;
        }

        CORRADE_INTERNAL_ASSERT(nextFallbackAttribute < Containers::arraySize(fallbackAttributes));

        context = eglCreateContext(display, config, configuration.sharedContext(), fallbackAttributes);

    /* Fall back to (forward compatible) GL 2.1 if we are on binary NVidia/AMD
       drivers on Linux. Instead of creating forward-compatible context with
       highest available version, they force the version to the one specified,
       which is completely useless behavior. */
    } else {
        /* We need to make the context current to read out vendor string, so
           save the previous values so we can safely revert back without
           messing up the state */
        EGLSurface currentSurface = eglGetCurrentSurface(EGL_DRAW);
        EGLSurface currentReadSurface = eglGetCurrentSurface(EGL_READ);
        EGLContext currentContext = eglGetCurrentContext();
        if(!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context)) {
            Error{} << "Platform::WindowlessEglContext: cannot make context current:" << Implementation::eglErrorString(eglGetError());
            /* At this point the context doesn't have a ScopeGuard yet, destroy
               manually */
            eglDestroyContext(display, context);
            return;
        }

        /* The workaround check is the last so it doesn't appear in workaround
           list on unrelated drivers */
        const Containers::StringView vendorString = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
        /* Unlike GLFW/SDL2/WGL there's no Intel here because EGL doesn't work
           with native drivers on Windows, only though ANGLE etc, and those
           don't suffer from this issue. */
        if((vendorString == "NVIDIA Corporation"_s ||
            vendorString == "ATI Technologies Inc."_s)
           && (!magnumContext || !magnumContext->isDriverWorkaroundDisabled("no-forward-compatible-core-context"_s)))
        {
            /* Schedule the core context for destruction. It was made current
               above so the actual destruction happens only after the
               eglMakeCurrent() call below. Also at this point the context
               doesn't have a ScopeGuard yet so we can destroy manually. */
            eglDestroyContext(display, context);

            /* Create a compatibility context instead */
            /** @todo duplicated three times, do better */
            GLint fallbackAttributes[5] = {
                /* Discard the ForwardCompatible flag for the fallback.
                   Compared to the above case of a 2.1 fallback it's not really
                   needed here (AFAIK it works in both cases), but let's be
                   consistent. Also mask out the upper 32bits used for other
                   flags. */
                EGL_CONTEXT_FLAGS_KHR, EGLint(UnsignedLong(flags & ~Configuration::Flag::ForwardCompatible) & 0xffffffffu),

                /* The rest is added dynamically */
                EGL_NONE, EGL_NONE, /* EGL_CONTEXT_OPENGL_NO_ERROR_KHR */
                EGL_NONE
            };
            std::size_t nextFallbackAttribute = 2;
            CORRADE_INTERNAL_ASSERT(fallbackAttributes[nextFallbackAttribute] == EGL_NONE);

            if(flags & Configuration::Flag::NoError) {
                fallbackAttributes[nextFallbackAttribute++] = EGL_CONTEXT_OPENGL_NO_ERROR_KHR;
                fallbackAttributes[nextFallbackAttribute++] = true;
            }

            CORRADE_INTERNAL_ASSERT(nextFallbackAttribute < Containers::arraySize(fallbackAttributes));

            context = eglCreateContext(display, config, configuration.sharedContext(), fallbackAttributes);
        }

        /* Revert back the old context. This isn't expected to fail as the
           context was current right before. */
        CORRADE_INTERNAL_ASSERT_OUTPUT(eglMakeCurrent(display, currentSurface, currentReadSurface, currentContext));
    }
    #endif

    if(!context) {
        Error{} << "Platform::WindowlessEglContext: cannot create EGL context:" << Implementation::eglErrorString(eglGetError());
        return;
    }
    Containers::ScopeGuard destroyContext{[display, context]{
        /* The context isn't made current during the constructor so unlike the
           destructor we don't need to call eglMakeCurrent() here */
        eglDestroyContext(display, context);
    }};

    #ifdef CORRADE_TARGET_WINDOWS
    /* ANGLE's EGL on Windows needs has an actual window, and so it also needs
       a surface. Assuming this is only needed there, i.e. that the window was
       created with the `eglGetDisplay(deviceContext)` code path above, not the
       `eglGetPlatformDisplayEXT()` nor the shared context code path, meaning
       this assert should never fire in reality. But if it does, provide a
       meaningful message at least. */
    /** @todo Investigate if this is still needed by ANGLE, or if there's any
        non-ANGLE EGL implementation at all, and if it can work without, do
        the surface setup for ANGLE only. Ideally, the window creation code
        should be removed altogether or further restricted, definitely *not*
        copied over to the other two code paths. */
    CORRADE_ASSERT(window != HWND{},
        "Platform::WindowlessEglContext: sorry, surfaceless multi-device or shared EGL context not implemented on Windows", );
    const EGLSurface surface = eglCreateWindowSurface(display, config, window, nullptr);

    #elif defined(MAGNUM_TARGET_GLES) && !defined(MAGNUM_TARGET_WEBGL)
    /* Android Emulator can run with a SwiftShader GPU and thus needs some of
       the SwiftShader context creation workarounds. However, it's impossible
       to detect, as EGL_VERSION is always "1.4 Android META-EGL" and
       EGL_VENDOR always "Android". As there's nothing that would hint at
       SwiftShader being used, we conservatively assume every emulator can be a
       SwiftShader. But that's not easy either, the only vague hint that we're
       dealing with an emulator is the HOSTNAME env var, which is set to e.g.
       generic_x86, but to e.g. HWVTR on a device, so try that. */
    const bool swiftShaderNeedsSurface =
        #ifndef CORRADE_TARGET_ANDROID
        version.contains("SwiftShader"_s) &&
        #else
        Containers::StringView{std::getenv("HOSTNAME")}.contains("generic"_s) && (!magnumContext || !magnumContext->isDriverWorkaroundDisabled("android-generic-hostname-might-be-swiftshader"_s)) &&
        #endif
        (!magnumContext || !magnumContext->isDriverWorkaroundDisabled("swiftshader-egl-context-needs-pbuffer"_s));

    /* SwiftShader 3.3 needs some pbuffer, otherwise it crashes somewhere deep
       inside when making the context current. (Android's) SwiftShader 4.0
       needs it too, but doesn't crash, only fails to make the context current
       with EGL_BAD_MATCH. Version 4.1 doesn't need this workaround anymore. */
    /*mutable*/ EGLSurface surface{};
    Containers::ScopeGuard destroySurface{NoCreate};
    if(swiftShaderNeedsSurface) {
        EGLint surfaceAttributes[] = {
            EGL_WIDTH, 32,
            EGL_HEIGHT, 32,
            EGL_NONE
        };
        surface = eglCreatePbufferSurface(display, config, surfaceAttributes);
    }
    #endif

    /* Common handling for surface being needed but failed creation on either
       Windows or SwiftShader */
    #if defined(CORRADE_TARGET_WINDOWS) || (defined(MAGNUM_TARGET_GLES) && !defined(MAGNUM_TARGET_WEBGL))
    if(!surface
        #ifndef CORRADE_TARGET_WINDOWS
        && swiftShaderNeedsSurface
        #endif
    ) {
        Error{} << "Platform::WindowlessEglContext: cannot create window surface:" << Implementation::eglErrorString(eglGetError());
        return;
    }
    if(surface)
        destroySurface = Containers::ScopeGuard{[display, surface]{
            eglDestroySurface(display, surface);
        }};
    #endif

    /* Everything went well, save the variables to members and free the guards.
       Done this way to prevent accidents where a creation failure would result
       in _context etc. set to some dangling value. */
    CORRADE_INTERNAL_ASSERT(!_display && !_context);
    _display = display;
    _context = context;
    terminateDisplay.release();
    destroyContext.release();
    #ifdef CORRADE_TARGET_WINDOWS
    CORRADE_INTERNAL_ASSERT(!_window && !_deviceContext);
    _window = window;
    _deviceContext = deviceContext;
    destroyWindow.release();
    releaseDeviceContext.release();
    #endif
    #if defined(CORRADE_TARGET_WINDOWS) || (defined(MAGNUM_TARGET_GLES) && !defined(MAGNUM_TARGET_WEBGL))
    CORRADE_INTERNAL_ASSERT(!_surface);
    _surface = surface;
    destroySurface.release();
    #endif
}

WindowlessEglContext::WindowlessEglContext(WindowlessEglContext&& other) noexcept:
    #ifndef MAGNUM_TARGET_WEBGL
    _sharedContext{other._sharedContext},
    #endif
    #ifdef CORRADE_TARGET_WINDOWS
    _window{other._window},
    _deviceContext{other._deviceContext},
    #endif
    _display{other._display}, _context{other._context}
    #if defined(CORRADE_TARGET_WINDOWS) || (defined(MAGNUM_TARGET_GLES) && !defined(MAGNUM_TARGET_WEBGL))
    , _surface{other._surface}
    #endif
{
    #ifndef MAGNUM_TARGET_WEBGL
    other._sharedContext = false;
    #endif
    #ifdef CORRADE_TARGET_WINDOWS
    other._window = {};
    other._deviceContext = {};
    #endif
    other._display = {};
    other._context = {};
    #if defined(CORRADE_TARGET_WINDOWS) || (defined(MAGNUM_TARGET_GLES) && !defined(MAGNUM_TARGET_WEBGL))
    other._surface = {};
    #endif
}

WindowlessEglContext::~WindowlessEglContext() {
    /* Either all should be there or neither, except for _surface and _window
       which might not be needed in all cases. */
    if(_context) {
        CORRADE_INTERNAL_ASSERT(_display);

        /* eglDestroyContext() doesn't actually destroy the context if it's
           still current, it's only destroyed once eglMakeCurrent() makes some
           other context current. Not calling eglMakeCurrent() here would cause
           the switch to previous context in the constructor to fail if one
           creates an EGL context again for a second time --- we switch from
           the (now zombie) context to a new one to read the vendor string for
           the "no-forward-compatible-core-context" workaround, at which point
           the zombie gets finally killed, which then means we wouldn't be able
           to eglMakeCurrent() it back after. */
        if(eglGetCurrentContext() == _context)
            eglMakeCurrent(_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(_display, _context);

        #if defined(CORRADE_TARGET_WINDOWS) || (defined(MAGNUM_TARGET_GLES) && !defined(MAGNUM_TARGET_WEBGL))
        if(_surface)
            eglDestroySurface(_display, _surface);
        #endif

        /* Don't terminate EGL if we're a shared context as it would kill all
           others as well. In case of a shared context it's expected that the
           first instance of WindowlessEglContext in the shared chain is
           destroyed last, calling eglTerminate() after all others are gone. */
        if(
            #ifndef MAGNUM_TARGET_WEBGL
            !_sharedContext &&
            #endif
            _display) eglTerminate(_display);

        #ifdef CORRADE_TARGET_WINDOWS
        /* If a window is there, device context should be as well, otherwise
           not */
        if(_window) {
            CORRADE_INTERNAL_ASSERT(_deviceContext);
            ReleaseDC(_window, _deviceContext);
            DestroyWindow(_window);
        } else CORRADE_INTERNAL_ASSERT(!_deviceContext);
        #endif

    } else {
        CORRADE_INTERNAL_ASSERT(!_display);
        #if defined(CORRADE_TARGET_WINDOWS) || (defined(MAGNUM_TARGET_GLES) && !defined(MAGNUM_TARGET_WEBGL))
        CORRADE_INTERNAL_ASSERT(!_surface);
        #endif
        #ifdef CORRADE_TARGET_WINDOWS
        CORRADE_INTERNAL_ASSERT(!_deviceContext && !_window);
        #endif
    };
}

WindowlessEglContext& WindowlessEglContext::operator=(WindowlessEglContext&& other) noexcept {
    using Utility::swap;
    #ifndef MAGNUM_TARGET_WEBGL
    swap(other._sharedContext, _sharedContext);
    #endif
    swap(other._display, _display);
    swap(other._context, _context);
    #if defined(CORRADE_TARGET_WINDOWS) || (defined(MAGNUM_TARGET_GLES) && !defined(MAGNUM_TARGET_WEBGL))
    swap(other._surface, _surface);
    #endif
    #ifdef CORRADE_TARGET_WINDOWS
    swap(other._window, _window);
    swap(other._deviceContext, _deviceContext);
    #endif
    return *this;
}

bool WindowlessEglContext::makeCurrent() {
    #if defined(MAGNUM_TARGET_GLES) && !defined(MAGNUM_TARGET_WEBGL)
    /* _surface is EGL_NO_SURFACE everywhere except on SwiftShader. See above
       for details. */
    if(eglMakeCurrent(_display, _surface, _surface, _context))
        return true;
    #else
    if(eglMakeCurrent(_display, EGL_NO_SURFACE, EGL_NO_SURFACE, _context))
        return true;
    #endif

    Error{} << "Platform::WindowlessEglApplication::makeCurrent(): cannot make context current:" << Implementation::eglErrorString(eglGetError());
    return false;
}

bool WindowlessEglContext::release() {
    if(eglMakeCurrent(_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT))
        return true;

    Error{} << "Platform::WindowlessEglApplication::release(): cannot release current context:" << Implementation::eglErrorString(eglGetError());
    return false;
}

WindowlessEglContext::Configuration::Configuration()
    #ifndef MAGNUM_TARGET_WEBGL
    : _device{}
    #endif
{
    GL::Context::Configuration::addFlags(GL::Context::Configuration::Flag::Windowless);
    #ifndef MAGNUM_TARGET_GLES
    addFlags(Flag::ForwardCompatible);
    #endif
}

WindowlessEglApplication::WindowlessEglApplication(const Arguments& arguments, const Configuration& configuration): WindowlessEglApplication{arguments, NoCreate} {
    createContext(configuration);
}

WindowlessEglApplication::WindowlessEglApplication(const Arguments& arguments, NoCreateT): _glContext{NoCreate} {
    Utility::Arguments args{"magnum"};
    #ifndef MAGNUM_TARGET_WEBGL
    args.addOption("device", "").setHelp("device", "GPU device to use", "N")
        .setFromEnvironment("device")
        .addOption("cuda-device", "").setHelp("cuda-device", "CUDA device to use. Takes precedence over --magnum-device.", "N")
        .setFromEnvironment("cuda-device");
    #endif
    _context.emplace(NoCreate, args, arguments.argc, arguments.argv);

    #ifndef MAGNUM_TARGET_WEBGL
    if(args.value("device").empty())
        _commandLineDevice = ~UnsignedInt{};
    else
        _commandLineDevice = args.value<UnsignedInt>("device");

    if (args.value("cuda-device").empty())
        _commandLineCudaDevice = ~UnsignedInt{};
    else
        _commandLineCudaDevice = args.value<UnsignedInt>("cuda-device");
    #endif
}

void WindowlessEglApplication::createContext() { createContext({}); }

void WindowlessEglApplication::createContext(const Configuration& configuration) {
    if(!tryCreateContext(configuration))
        std::exit(1);
}

bool WindowlessEglApplication::tryCreateContext(const Configuration& configuration) {
    CORRADE_ASSERT(_context->version() == GL::Version::None, "Platform::WindowlessEglApplication::tryCreateContext(): context already created", false);

    /* Command-line arguments override what's set programatically */
    Configuration mergedConfiguration{configuration};
    #ifndef MAGNUM_TARGET_WEBGL
    if(_commandLineDevice != ~UnsignedInt{})
        mergedConfiguration.setDevice(_commandLineDevice);
    if(_commandLineCudaDevice != ~UnsignedInt{})
        mergedConfiguration.setCudaDevice(_commandLineCudaDevice);
    #endif

    WindowlessEglContext glContext{mergedConfiguration, &*_context};
    if(!glContext.isCreated() || !glContext.makeCurrent() || !_context->tryCreate(configuration))
        return false;

    _glContext = Utility::move(glContext);
    return true;
}

#ifndef MAGNUM_TARGET_WEBGL
auto WindowlessEglContext::Configuration::setSharedContext(EGLDisplay display, EGLContext context) -> Configuration& {
    CORRADE_ASSERT((context == EGL_NO_CONTEXT) == (display == EGL_NO_DISPLAY),
        "Platform::WindowlessEglContext::Configuration::setSharedContext(): either both the context and the display have to be valid or both null", *this);
    _sharedDisplay = display;
    _sharedContext = context;
    return *this;
}
#endif

WindowlessEglApplication::~WindowlessEglApplication() = default;

}}
