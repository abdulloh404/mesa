/*
 * Copyright 2025 LunarG, Inc.
 * Copyright 2025 Google LLC
 * SPDX-License-Identifier: MIT
 */

#include "mtl_compiler.h"
#include "mtl_format.h"

#include <Metal/MTL4ComputePipeline.h>
#include <Metal/MTL4LibraryDescriptor.h>
#include <Metal/MTL4LibraryFunctionDescriptor.h>
#include <Metal/MTL4LinkingDescriptor.h>
#include <Metal/MTL4RenderPipeline.h>
#include <Metal/MTLDevice.h>
#include <Metal/MTLIntersectionFunctionTable.h>

/* Compiler */
mtl_compiler *
mtl_new_compiler(mtl_device *device)
{
   @autoreleasepool {
      id<MTLDevice> dev = (id<MTLDevice>)device;

      MTL4CompilerDescriptor *desc = [[MTL4CompilerDescriptor new] autorelease];

      NSError *error = nil;
      id<MTL4Compiler> compiler = [dev newCompilerWithDescriptor:desc error:&error];

      if (compiler == nil) {
         const char *message =
            error ? error.localizedDescription.UTF8String : "unknown error";
         fprintf(stderr, "Failed to create MTL4Compiler: %s\n", message);
      }

      return compiler;
   }
}

/* Library */
mtl_library *
mtl_new_library(mtl_compiler *compiler, const char *src,
                enum mtl_math_mode math_mode,
                enum mtl_math_floating_point_functions math_fp_fns)
{
   @autoreleasepool {
      id<MTL4Compiler> comp = (id<MTL4Compiler>)compiler;
      NSString *ns_src = [NSString stringWithCString:src encoding:NSASCIIStringEncoding];

      MTLCompileOptions *opts = [[MTLCompileOptions new] autorelease];
      /* TODO_KOSMICKRISP: MTLLanguageVersion4_0 causing vertex shader timeouts in
       * dEQP-VK.spirv_assembly.instruction.graphics.float16.logical.opisnan_vector_vert
       * on M1/2 */
      opts.languageVersion = MTLLanguageVersion3_2;
      opts.mathMode = (MTLMathMode)math_mode;
      opts.mathFloatingPointFunctions = (MTLMathFloatingPointFunctions)math_fp_fns;

      MTL4LibraryDescriptor *desc = [[MTL4LibraryDescriptor new] autorelease];
      desc.source = ns_src;
      desc.options = opts;

      NSError *error = nil;
      id<MTLLibrary> lib = [comp newLibraryWithDescriptor:desc error:&error];

      if (lib == nil) {
         /* KK_WORKAROUND_18 */
         if (error != nil && [(id)error isKindOfClass:[NSError class]]) {
            fprintf(stderr, "MTL4 library compilation failed: %s\n",
                    error.localizedDescription.UTF8String);
         }

         NSError *fallback_error = nil;
         lib = [comp.device newLibraryWithSource:ns_src
                                         options:opts
                                           error:&fallback_error];
         if (lib == nil) {
            const char *message =
               fallback_error ? fallback_error.localizedDescription.UTF8String
                              : "unknown error";
            fprintf(stderr, "Failed to create MTLLibrary: %s\n", message);
         }
      }

      return lib;
   }
}

mtl_function_descriptor *
mtl_new_library_function_descriptor(mtl_library *library, const char *entry_point)
{
   @autoreleasepool {
      id<MTLLibrary> lib = (id<MTLLibrary>)library;
      NSString *ns_entry_point = [NSString stringWithCString:entry_point encoding:NSASCIIStringEncoding];

      MTL4LibraryFunctionDescriptor *desc = [MTL4LibraryFunctionDescriptor new];
      desc.name = ns_entry_point;
      desc.library = lib;
      return desc;
   }
}

mtl_function *
mtl_new_function_with_name(mtl_library *library, const char *entry_point)
{
   @autoreleasepool {
      id<MTLLibrary> lib = (id<MTLLibrary>)library;
      NSString *name = [NSString stringWithCString:entry_point
                                          encoding:NSASCIIStringEncoding];
      return (mtl_function *)[lib newFunctionWithName:name];
   }
}

/* Compute pipeline */
mtl_compute_pipeline_state *
mtl_new_compute_pipeline_state(mtl_compiler *compiler,
                               mtl_function_descriptor *function,
                               uint64_t max_total_threads_per_threadgroup,
                               uint64_t max_call_stack_depth)
{
   @autoreleasepool {
      id<MTL4Compiler> comp = (id<MTL4Compiler>)compiler;

      MTL4ComputePipelineDescriptor *desc = [[MTL4ComputePipelineDescriptor new] autorelease];
      desc.computeFunctionDescriptor = (MTL4FunctionDescriptor *)function;
      desc.maxTotalThreadsPerThreadgroup = max_total_threads_per_threadgroup;

      MTL4PipelineStageDynamicLinkingDescriptor *dynamic_linking = nil;
      if (max_call_stack_depth > 0) {
         dynamic_linking =
            [[MTL4PipelineStageDynamicLinkingDescriptor new] autorelease];
         dynamic_linking.maxCallStackDepth = max_call_stack_depth;
      }

      NSError *error = nil;
      id<MTLComputePipelineState> pipeline =
         [comp newComputePipelineStateWithDescriptor:desc
                            dynamicLinkingDescriptor:dynamic_linking
                                 compilerTaskOptions:nil
                                               error:&error];

      if (pipeline == nil) {
         const char *message =
            error ? error.localizedDescription.UTF8String : "unknown error";
         fprintf(stderr, "Failed to create MTLComputePipelineState: %s\n",
                 message);
      }

      return pipeline;
   }
}

mtl_compute_pipeline_state *
mtl_new_compute_pipeline_state_with_linked_function(
   mtl_compiler *compiler, mtl_function_descriptor *function,
   mtl_function_descriptor *linked_function,
   uint64_t max_total_threads_per_threadgroup, uint64_t max_call_stack_depth)
{
   @autoreleasepool {
      id<MTL4Compiler> comp = (id<MTL4Compiler>)compiler;
      MTL4ComputePipelineDescriptor *desc =
         [[MTL4ComputePipelineDescriptor new] autorelease];
      desc.computeFunctionDescriptor = (MTL4FunctionDescriptor *)function;
      desc.maxTotalThreadsPerThreadgroup = max_total_threads_per_threadgroup;

      MTL4StaticLinkingDescriptor *linking =
         [[MTL4StaticLinkingDescriptor new] autorelease];
      linking.functionDescriptors =
         @[(MTL4FunctionDescriptor *)linked_function];
      desc.staticLinkingDescriptor = linking;

      MTL4PipelineStageDynamicLinkingDescriptor *dynamic_linking = nil;
      if (max_call_stack_depth > 0) {
         dynamic_linking =
            [[MTL4PipelineStageDynamicLinkingDescriptor new] autorelease];
         dynamic_linking.maxCallStackDepth = max_call_stack_depth;
      }

      NSError *error = nil;
      id<MTLComputePipelineState> pipeline =
         [comp newComputePipelineStateWithDescriptor:desc
                            dynamicLinkingDescriptor:dynamic_linking
                                 compilerTaskOptions:nil
                                               error:&error];
      if (pipeline == nil) {
         const char *message =
            error ? error.localizedDescription.UTF8String : "unknown error";
         fprintf(stderr,
                 "Failed to create linked MTLComputePipelineState: %s\n",
                 message);
      }

      return pipeline;
   }
}

mtl_intersection_function_table *
mtl_new_intersection_function_table(mtl_compute_pipeline_state *pipeline,
                                    uint32_t function_count)
{
   @autoreleasepool {
      id<MTLComputePipelineState> state = (id<MTLComputePipelineState>)pipeline;
      MTLIntersectionFunctionTableDescriptor *desc =
         [MTLIntersectionFunctionTableDescriptor
            intersectionFunctionTableDescriptor];
      desc.functionCount = function_count;
      return (mtl_intersection_function_table *)[state
         newIntersectionFunctionTableWithDescriptor:desc];
   }
}

mtl_function_handle *
mtl_compute_state_function_handle_with_function(
   mtl_compute_pipeline_state *pipeline, mtl_function *function)
{
   @autoreleasepool {
      id<MTLComputePipelineState> state = (id<MTLComputePipelineState>)pipeline;
      id<MTLFunction> fn = (id<MTLFunction>)function;
      return (mtl_function_handle *)[[state functionHandleWithFunction:fn]
         retain];
   }
}

void
mtl_intersection_function_table_set_function(
   mtl_intersection_function_table *table, mtl_function_handle *function,
   uint32_t index)
{
   @autoreleasepool {
      id<MTLIntersectionFunctionTable> t =
         (id<MTLIntersectionFunctionTable>)table;
      [t setFunction:(id<MTLFunctionHandle>)function atIndex:index];
   }
}

uint64_t
mtl_intersection_function_table_get_gpu_resource_id(
   mtl_intersection_function_table *table)
{
   @autoreleasepool {
      id<MTLIntersectionFunctionTable> t =
         (id<MTLIntersectionFunctionTable>)table;
      return t.gpuResourceID._impl;
   }
}

/* Render pipeline descriptor */
mtl_render_pipeline_descriptor *
mtl_new_render_pipeline_descriptor()
{
   @autoreleasepool {
      return [MTL4RenderPipelineDescriptor new];
   }
}

void
mtl_render_pipeline_descriptor_set_vertex_shader(mtl_render_pipeline_descriptor *descriptor,
                                                 mtl_function_descriptor *shader)
{
   @autoreleasepool {
      MTL4RenderPipelineDescriptor *desc = (MTL4RenderPipelineDescriptor *)descriptor;
      desc.vertexFunctionDescriptor = (MTL4FunctionDescriptor *)shader;
   }
}

void
mtl_render_pipeline_descriptor_set_fragment_shader(mtl_render_pipeline_descriptor *descriptor,
                                                   mtl_function_descriptor *shader)
{
   @autoreleasepool {
      MTL4RenderPipelineDescriptor *desc = (MTL4RenderPipelineDescriptor *)descriptor;
      desc.fragmentFunctionDescriptor = (MTL4FunctionDescriptor *)shader;
   }
}

void
mtl_render_pipeline_descriptor_set_input_primitive_topology(mtl_render_pipeline_descriptor *descriptor,
                                                            enum mtl_primitive_topology_class class)
{
   @autoreleasepool {
      MTL4RenderPipelineDescriptor *desc = (MTL4RenderPipelineDescriptor *)descriptor;
      desc.inputPrimitiveTopology = (MTLPrimitiveTopologyClass)class;
   }
}

void
mtl_render_pipeline_descriptor_set_color_attachment_format(mtl_render_pipeline_descriptor *descriptor,
                                                           uint8_t index,
                                                           enum mtl_pixel_format format)
{
   @autoreleasepool {
      MTL4RenderPipelineDescriptor *desc = (MTL4RenderPipelineDescriptor *)descriptor;
      desc.colorAttachments[index].pixelFormat = (MTLPixelFormat)format;
   }
}

void
mtl_render_pipeline_descriptor_set_raster_sample_count(mtl_render_pipeline_descriptor *descriptor,
                                                       uint32_t sample_count)
{
   @autoreleasepool {
      MTL4RenderPipelineDescriptor *desc = (MTL4RenderPipelineDescriptor *)descriptor;
      desc.rasterSampleCount = sample_count;
   }
}

void
mtl_render_pipeline_descriptor_set_alpha_to_coverage(mtl_render_pipeline_descriptor *descriptor,
                                                     bool enabled)
{
   @autoreleasepool {
      MTL4RenderPipelineDescriptor *desc = (MTL4RenderPipelineDescriptor *)descriptor;
      desc.alphaToCoverageState = enabled ? MTL4AlphaToCoverageStateEnabled : MTL4AlphaToCoverageStateDisabled;
   }
}

void
mtl_render_pipeline_descriptor_set_alpha_to_one(mtl_render_pipeline_descriptor *descriptor,
                                                bool enabled)
{
   @autoreleasepool {
      MTL4RenderPipelineDescriptor *desc = (MTL4RenderPipelineDescriptor *)descriptor;
      desc.alphaToOneState = enabled ? MTL4AlphaToOneStateEnabled : MTL4AlphaToOneStateDisabled;
   }
}

void
mtl_render_pipeline_descriptor_set_rasterization_enabled(mtl_render_pipeline_descriptor *descriptor,
                                                         bool enabled)
{
   @autoreleasepool {
      MTL4RenderPipelineDescriptor *desc = (MTL4RenderPipelineDescriptor *)descriptor;
      desc.rasterizationEnabled = enabled;
   }
}

void
mtl_render_pipeline_descriptor_set_max_vertex_amplification_count(mtl_render_pipeline_descriptor *descriptor,
                                                                  uint32_t count)
{
   @autoreleasepool {
      MTL4RenderPipelineDescriptor *desc = (MTL4RenderPipelineDescriptor *)descriptor;
      desc.maxVertexAmplificationCount = count;
   }
}

/* Render pipeline */
mtl_render_pipeline_state *
mtl_new_render_pipeline(mtl_compiler *compiler, mtl_render_pass_descriptor *descriptor)
{
   @autoreleasepool {
      id<MTL4Compiler> comp = (id<MTL4Compiler>)compiler;
      MTL4RenderPipelineDescriptor *desc = (MTL4RenderPipelineDescriptor *)descriptor;

      NSError *error = nil;
      id<MTLRenderPipelineState> pipeline = [comp newRenderPipelineStateWithDescriptor:desc compilerTaskOptions:nil
                                                                                 error:&error];

      if (pipeline == nil) {
         fprintf(stderr, "Failed to create MTLRenderPipelineState: %s\n", [error.localizedDescription UTF8String]);
      }

      return pipeline;
   }
}
