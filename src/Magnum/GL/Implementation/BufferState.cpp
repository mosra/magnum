/*
    This file is part of Magnum.

    Copyright © 2010, 2011, 2012, 2013, 2014, 2015, 2016, 2017, 2018, 2019,
                2020, 2021, 2022, 2023, 2024, 2025, 2026
              Vladimír Vondruš <mosra@centrum.cz>
    Copyright © 2022 Pablo Escobar <mail@rvrs.in>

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

#include "BufferState.h"

#include <Corrade/Containers/StringView.h>
#include <Corrade/Utility/Assert.h>

#include "Magnum/GL/Context.h"
#include "Magnum/GL/Extensions.h"
#include "Magnum/GL/Implementation/State.h"

namespace Magnum { namespace GL { namespace Implementation {

using namespace Containers::Literals;

const Buffer::TargetHint BufferState::targetForIndex[] = {
    Buffer::TargetHint::Array,
    Buffer::TargetHint::ElementArray,
    #ifndef MAGNUM_TARGET_GLES2
    Buffer::TargetHint::CopyRead,
    Buffer::TargetHint::CopyWrite,
    Buffer::TargetHint::PixelPack,
    Buffer::TargetHint::PixelUnpack,
    Buffer::TargetHint::TransformFeedback,
    Buffer::TargetHint::Uniform,
    #ifndef MAGNUM_TARGET_WEBGL
    Buffer::TargetHint::AtomicCounter,
    Buffer::TargetHint::DispatchIndirect,
    Buffer::TargetHint::DrawIndirect,
    Buffer::TargetHint::ShaderStorage,
    Buffer::TargetHint::Texture,
    #endif
    #endif
    #ifndef MAGNUM_TARGET_GLES
    Buffer::TargetHint::Parameter
    #endif
};

std::size_t BufferState::indexForTarget(Buffer::TargetHint target) {
    switch(target) {
        case Buffer::TargetHint::Array:             return 1;
        case Buffer::TargetHint::ElementArray:      return 2;
        #ifndef MAGNUM_TARGET_GLES2
        case Buffer::TargetHint::CopyRead:          return 3;
        case Buffer::TargetHint::CopyWrite:         return 4;
        case Buffer::TargetHint::PixelPack:         return 5;
        case Buffer::TargetHint::PixelUnpack:       return 6;
        case Buffer::TargetHint::TransformFeedback: return 7;
        case Buffer::TargetHint::Uniform:           return 8;
        #ifndef MAGNUM_TARGET_WEBGL
        case Buffer::TargetHint::AtomicCounter:     return 9;
        case Buffer::TargetHint::DispatchIndirect:  return 10;
        case Buffer::TargetHint::DrawIndirect:      return 11;
        case Buffer::TargetHint::ShaderStorage:     return 12;
        case Buffer::TargetHint::Texture:           return 13;
        #endif
        #endif
        #ifndef MAGNUM_TARGET_GLES
        case Buffer::TargetHint::Parameter:         return 14;
        #endif
    }

    CORRADE_INTERNAL_ASSERT_UNREACHABLE(); /* LCOV_EXCL_LINE */
}

BufferState::BufferState(Context& context, Containers::StaticArrayView<Implementation::ExtensionCount, const char*> extensions): bindings()
    #ifndef MAGNUM_TARGET_GLES2
    #ifndef MAGNUM_TARGET_GLES
    , minMapAlignment(0)
    #endif
    #ifndef MAGNUM_TARGET_WEBGL
    , maxAtomicCounterBindings{0}, maxShaderStorageBindings{0}, shaderStorageOffsetAlignment{0}
    #endif
    , uniformOffsetAlignment{0}, maxUniformBindings{0}
    #endif
{
    /* DSA except Intel Windows, because I have no patience for that anymore,
       and except NVidia Quadro / RTX PRO cards on Windows. DSA/non-DSA
       creation handled below. */
    #ifndef MAGNUM_TARGET_GLES
    if(context.isExtensionSupported<Extensions::ARB::direct_state_access>()
        #ifdef CORRADE_TARGET_WINDOWS
        && (!(context.detectedDriver() & Context::DetectedDriver::IntelWindows) || context.isDriverWorkaroundDisabled("intel-windows-crazy-broken-buffer-dsa"_s))
        /* Quadro / RTX PRO cards don't have GeForce in the renderer string.
           Another way to check is for GL_MAX_SAMPLES which is 64 for those. */
        && (!(context.detectedDriver() & Context::DetectedDriver::NVidia) || context.rendererString().contains("GeForce"_s) || context.isDriverWorkaroundDisabled("nv-quadro-windows-broken-buffer-dsa"_s))
        #endif
    ) {
        extensions[Extensions::ARB::direct_state_access::Index] =
                   Extensions::ARB::direct_state_access::string();

        copyImplementation = &Buffer::copyImplementationDSA;
        storageImplementation = &Buffer::storageImplementationDSA;
        getParameterImplementation = &Buffer::getParameterImplementationDSA;
        getSubDataImplementation = &Buffer::getSubDataImplementationDSA;
        dataImplementation = &Buffer::dataImplementationDSA;
        subDataImplementation = &Buffer::subDataImplementationDSA;
        mapImplementation = &Buffer::mapImplementationDSA;
        mapRangeImplementation = &Buffer::mapRangeImplementationDSA;
        flushMappedRangeImplementation = &Buffer::flushMappedRangeImplementationDSA;
        unmapImplementation = &Buffer::unmapImplementationDSA;
    } else
    #endif
    {
        #ifndef MAGNUM_TARGET_GLES2
        copyImplementation = &Buffer::copyImplementationDefault;
        #endif
        #if !defined(MAGNUM_TARGET_GLES2) && !defined(MAGNUM_TARGET_WEBGL)
        storageImplementation = &Buffer::storageImplementationDefault;
        #endif
        getParameterImplementation = &Buffer::getParameterImplementationDefault;
        #if !defined(MAGNUM_TARGET_GLES) || (defined(MAGNUM_TARGET_WEBGL) && !defined(MAGNUM_TARGET_GLES2) && __EMSCRIPTEN_MAJOR__*10000 + __EMSCRIPTEN_MINOR__*100 + __EMSCRIPTEN_TINY__ >= 20017)
        getSubDataImplementation = &Buffer::getSubDataImplementationDefault;
        #endif
        dataImplementation = &Buffer::dataImplementationDefault;
        subDataImplementation = &Buffer::subDataImplementationDefault;
        #ifndef MAGNUM_TARGET_WEBGL
        mapImplementation = &Buffer::mapImplementationDefault;
        mapRangeImplementation = &Buffer::mapRangeImplementationDefault;
        flushMappedRangeImplementation = &Buffer::flushMappedRangeImplementationDefault;
        unmapImplementation = &Buffer::unmapImplementationDefault;
        #endif
    }

    /* DSA creation, except Intel Windows like above. OTOH using the
       glCreateBuffer() API even with the "nv-quadro-windows-broken-buffer-dsa"
       workaround as otherwise the mesh VAO + DSA code paths can cause GL
       errors or even crashes if attempting to attach empty index or vertex
       buffers -- i.e., glGenBuffers() doesn't actually create the buffer, so
       attempting to call glVertexArrayElementBuffer() with such a buffer leads
       to a GL error, and then (once filling the buffer) drawing such a mesh
       leads to a crash because it's trying to fetch the indices from CPU-side
       null pointer.

       See the MeshGLTest::addEmptyBuffer() test for a repro case. */
    #ifndef MAGNUM_TARGET_GLES
    if(context.isExtensionSupported<Extensions::ARB::direct_state_access>()
        #ifdef CORRADE_TARGET_WINDOWS
        && (!(context.detectedDriver() & Context::DetectedDriver::IntelWindows) ||
        context.isDriverWorkaroundDisabled("intel-windows-crazy-broken-buffer-dsa"_s))
        #endif
    ) {
        extensions[Extensions::ARB::direct_state_access::Index] =
                   Extensions::ARB::direct_state_access::string();

        createImplementation = &Buffer::createImplementationDSA;
    } else
    #endif
    {
        createImplementation = &Buffer::createImplementationDefault;
    }

    #ifndef MAGNUM_TARGET_GLES
    if(context.isExtensionSupported<Extensions::ARB::invalidate_subdata>()) {
        extensions[Extensions::ARB::invalidate_subdata::Index] =
                   Extensions::ARB::invalidate_subdata::string();

        invalidateImplementation = &Buffer::invalidateImplementationARB;
        invalidateSubImplementation = &Buffer::invalidateSubImplementationARB;
    } else
    #endif
    {
        invalidateImplementation = &Buffer::invalidateImplementationNoOp;
        invalidateSubImplementation = &Buffer::invalidateSubImplementationNoOp;
    }

    #ifndef MAGNUM_TARGET_GLES2
    #ifndef MAGNUM_TARGET_GLES
    if(context.isExtensionSupported<Extensions::ARB::multi_bind>()) {
        extensions[Extensions::ARB::multi_bind::Index] =
                   Extensions::ARB::multi_bind::string();

        bindBasesImplementation = &Buffer::bindImplementationMulti;
        bindRangesImplementation = &Buffer::bindImplementationMulti;
    } else
    #endif
    {
        bindBasesImplementation = &Buffer::bindImplementationFallback;
        bindRangesImplementation = &Buffer::bindImplementationFallback;
    }
    #endif

    #ifndef MAGNUM_TARGET_GLES
    if(context.isExtensionSupported<Extensions::ARB::direct_state_access>() &&
      (context.detectedDriver() & Context::DetectedDriver::Svga3D) &&
      !context.isDriverWorkaroundDisabled("svga3d-broken-dsa-bufferdata"_s))
    {
        dataImplementation = &Buffer::dataImplementationDefault;
    }
    #endif

    #if defined(MAGNUM_TARGET_GLES) && !defined(MAGNUM_TARGET_GLES2) && !defined(MAGNUM_TARGET_WEBGL)
    if((context.detectedDriver() & Context::DetectedDriver::SwiftShader) &&
      !context.isDriverWorkaroundDisabled("swiftshader-broken-xfb-buffer-binding-target"_s))
    {
        setTargetHintImplementation = &Buffer::setTargetHintImplementationSwiftShader;
    } else
    #endif
    {
        setTargetHintImplementation = &Buffer::setTargetHintImplementationDefault;
    }

    #if defined(CORRADE_TARGET_APPLE) && !defined(MAGNUM_TARGET_GLES)
    if(!context.isDriverWorkaroundDisabled("apple-buffer-texture-unbind-on-buffer-modify"_s)) {
        dataImplementation = &Buffer::dataImplementationApple;
        subDataImplementation = &Buffer::subDataImplementationApple;
        mapImplementation = &Buffer::mapImplementationApple;
        mapRangeImplementation = &Buffer::mapRangeImplementationApple;
        unmapImplementation = &Buffer::unmapImplementationApple;
        /* No need for Apple-specific invalidate*Implementation, as the
           extension isn't supported anyway */
        CORRADE_INTERNAL_ASSERT(!context.isExtensionSupported<Extensions::ARB::invalidate_subdata>());
    }
    #endif

    #ifdef MAGNUM_TARGET_GLES
    static_cast<void>(context);
    static_cast<void>(extensions);
    #endif
}

void BufferState::reset() {
    for(GLuint& i: bindings)
        i = State::DisengagedBinding;
}

}}}
