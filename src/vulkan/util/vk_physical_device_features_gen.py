COPYRIGHT=u"""
/* Copyright © 2021 Intel Corporation
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */
"""

import argparse
from collections import OrderedDict
from dataclasses import dataclass, field
import os
import re
import sys
import xml.etree.ElementTree as et

import mako
from mako.template import Template
from vk_extensions import Requirements, get_all_required, filter_api, \
                          extension_order, get_all_exts_from_xml, \
                          ExtensionDepExpr, VkComponentVersion

RENAMED_FEATURES = {
    # See https://gitlab.freedesktop.org/mesa/mesa/-/merge_requests/17272#note_1446477 for details
    ('BufferDeviceAddressFeaturesEXT', 'bufferDeviceAddressCaptureReplay'): 'bufferDeviceAddressCaptureReplayEXT',

    ('MeshShaderFeaturesNV', 'taskShader'): 'taskShaderNV',
    ('MeshShaderFeaturesNV', 'meshShader'): 'meshShaderNV',

    ('CooperativeMatrixFeaturesNV', 'cooperativeMatrix'): 'cooperativeMatrixNV',
    ('CooperativeMatrixFeaturesNV', 'cooperativeMatrixRobustBufferAccess'): 'cooperativeMatrixRobustBufferAccessNV',

    ('DeviceGeneratedCommandsFeaturesNV', 'deviceGeneratedCommands'): 'deviceGeneratedCommandsNV',

    ("RayTracingInvocationReorderFeaturesNV", "rayTracingInvocationReorder"): "rayTracingInvocationReorderNV",

    ('FaultFeaturesEXT', 'deviceFault'): 'deviceFaultEXT',
    ('FaultFeaturesEXT', 'deviceFaultVendorBinary'): 'deviceFaultVendorBinaryEXT',

    ('OpacityMicromapFeaturesEXT', 'micromap'): 'micromapEXT',

    ('CooperativeMatrix2FeaturesNV', 'cooperativeMatrixConversions'): 'cooperativeMatrixConversionsNV',
    ('CooperativeMatrix2FeaturesNV', 'cooperativeMatrixReductions'): 'cooperativeMatrixReductionsNV',
    ('CooperativeMatrix2FeaturesNV', 'cooperativeMatrixPerElementOperations'): 'cooperativeMatrixPerElementOperationsNV',
}

KNOWN_ALIASES = [
    (['Vulkan11Features', '16BitStorageFeatures'], ['storageBuffer16BitAccess', 'uniformAndStorageBuffer16BitAccess', 'storagePushConstant16', 'storageInputOutput16']),
    (['Vulkan11Features', 'MultiviewFeatures'], ['multiview', 'multiviewGeometryShader', 'multiviewTessellationShader']),
    (['Vulkan11Features', 'VariablePointersFeatures'], ['variablePointersStorageBuffer', 'variablePointers']),
    (['Vulkan11Features', 'ProtectedMemoryFeatures'], ['protectedMemory']),
    (['Vulkan11Features', 'SamplerYcbcrConversionFeatures'], ['samplerYcbcrConversion']),
    (['Vulkan11Features', 'ShaderDrawParametersFeatures'], ['shaderDrawParameters']),

    (['Vulkan12Features', '8BitStorageFeatures'], ['storageBuffer8BitAccess', 'uniformAndStorageBuffer8BitAccess', 'storagePushConstant8']),
    (['Vulkan12Features', 'ShaderAtomicInt64Features'], ['shaderBufferInt64Atomics', 'shaderSharedInt64Atomics']),
    (['Vulkan12Features', 'ShaderFloat16Int8Features'], ['shaderFloat16', 'shaderInt8']),
    (
        ['Vulkan12Features', 'DescriptorIndexingFeatures'],
        [
            'shaderInputAttachmentArrayDynamicIndexing',
            'shaderUniformTexelBufferArrayDynamicIndexing',
            'shaderStorageTexelBufferArrayDynamicIndexing',
            'shaderUniformBufferArrayNonUniformIndexing',
            'shaderSampledImageArrayNonUniformIndexing',
            'shaderStorageBufferArrayNonUniformIndexing',
            'shaderStorageImageArrayNonUniformIndexing',
            'shaderInputAttachmentArrayNonUniformIndexing',
            'shaderUniformTexelBufferArrayNonUniformIndexing',
            'shaderStorageTexelBufferArrayNonUniformIndexing',
            'descriptorBindingUniformBufferUpdateAfterBind',
            'descriptorBindingSampledImageUpdateAfterBind',
            'descriptorBindingStorageImageUpdateAfterBind',
            'descriptorBindingStorageBufferUpdateAfterBind',
            'descriptorBindingUniformTexelBufferUpdateAfterBind',
            'descriptorBindingStorageTexelBufferUpdateAfterBind',
            'descriptorBindingUpdateUnusedWhilePending',
            'descriptorBindingPartiallyBound',
            'descriptorBindingVariableDescriptorCount',
            'runtimeDescriptorArray',
        ],
    ),
    (['Vulkan12Features', 'ScalarBlockLayoutFeatures'], ['scalarBlockLayout']),
    (['Vulkan12Features', 'ImagelessFramebufferFeatures'], ['imagelessFramebuffer']),
    (['Vulkan12Features', 'UniformBufferStandardLayoutFeatures'], ['uniformBufferStandardLayout']),
    (['Vulkan12Features', 'ShaderSubgroupExtendedTypesFeatures'], ['shaderSubgroupExtendedTypes']),
    (['Vulkan12Features', 'SeparateDepthStencilLayoutsFeatures'], ['separateDepthStencilLayouts']),
    (['Vulkan12Features', 'HostQueryResetFeatures'], ['hostQueryReset']),
    (['Vulkan12Features', 'TimelineSemaphoreFeatures'], ['timelineSemaphore']),
    (['Vulkan12Features', 'BufferDeviceAddressFeatures', 'BufferDeviceAddressFeaturesEXT'], ['bufferDeviceAddress', 'bufferDeviceAddressMultiDevice']),
    (['Vulkan12Features', 'BufferDeviceAddressFeatures'], ['bufferDeviceAddressCaptureReplay']),
    (['Vulkan12Features', 'VulkanMemoryModelFeatures'], ['vulkanMemoryModel', 'vulkanMemoryModelDeviceScope', 'vulkanMemoryModelAvailabilityVisibilityChains']),

    (['Vulkan13Features', 'ImageRobustnessFeatures'], ['robustImageAccess']),
    (['Vulkan13Features', 'InlineUniformBlockFeatures'], ['inlineUniformBlock', 'descriptorBindingInlineUniformBlockUpdateAfterBind']),
    (['Vulkan13Features', 'PipelineCreationCacheControlFeatures'], ['pipelineCreationCacheControl']),
    (['Vulkan13Features', 'PrivateDataFeatures'], ['privateData']),
    (['Vulkan13Features', 'ShaderDemoteToHelperInvocationFeatures'], ['shaderDemoteToHelperInvocation']),
    (['Vulkan13Features', 'ShaderTerminateInvocationFeatures'], ['shaderTerminateInvocation']),
    (['Vulkan13Features', 'SubgroupSizeControlFeatures'], ['subgroupSizeControl', 'computeFullSubgroups']),
    (['Vulkan13Features', 'Synchronization2Features'], ['synchronization2']),
    (['Vulkan13Features', 'TextureCompressionASTCHDRFeatures'], ['textureCompressionASTC_HDR']),
    (['Vulkan13Features', 'ZeroInitializeWorkgroupMemoryFeatures'], ['shaderZeroInitializeWorkgroupMemory']),
    (['Vulkan13Features', 'DynamicRenderingFeatures'], ['dynamicRendering']),
    (['Vulkan13Features', 'ShaderIntegerDotProductFeatures'], ['shaderIntegerDotProduct']),
    (['Vulkan13Features', 'Maintenance4Features'], ['maintenance4']),
    (['Vulkan14Features', 'GlobalPriorityQueryFeatures'], ['globalPriorityQuery']),
    (
        ['Vulkan14Features', 'ShaderSubgroupRotateFeatures'],
        ['shaderSubgroupRotate', 'shaderSubgroupRotateClustered'],
    ),
    (['Vulkan14Features', 'ShaderFloatControls2Features'], ['shaderFloatControls2']),
    (['Vulkan14Features', 'ShaderExpectAssumeFeatures'], ['shaderExpectAssume']),
    (
        ['Vulkan14Features', 'LineRasterizationFeatures'],
        [
            'rectangularLines',
            'bresenhamLines',
            'smoothLines',
            'stippledRectangularLines',
            'stippledBresenhamLines',
            'stippledSmoothLines',
        ],
    ),
    (
        ['Vulkan14Features', 'VertexAttributeDivisorFeatures'],
        [
            'vertexAttributeInstanceRateDivisor',
            'vertexAttributeInstanceRateZeroDivisor',
        ],
    ),
    (['Vulkan14Features', 'IndexTypeUint8Features'], ['indexTypeUint8']),
    (['Vulkan14Features', 'DynamicRenderingLocalReadFeatures'], ['dynamicRenderingLocalRead']),
    (['Vulkan14Features', 'Maintenance5Features'], ['maintenance5']),
    (['Vulkan14Features', 'Maintenance6Features'], ['maintenance6']),
    (['Vulkan14Features', 'PipelineProtectedAccessFeatures'], ['pipelineProtectedAccess']),
    (['Vulkan14Features', 'PipelineRobustnessFeatures'], ['pipelineRobustness']),
    (['Vulkan14Features', 'HostImageCopyFeatures'], ['hostImageCopy']),
]

for (feature_structs, features) in KNOWN_ALIASES:
    for flag in features:
        for f in feature_structs:
            rename = (f, flag)
            assert rename not in RENAMED_FEATURES, f"{rename} already exists in RENAMED_FEATURES"
            RENAMED_FEATURES[rename] = flag

def get_renamed_feature(c_type, feature):
    return RENAMED_FEATURES.get((c_type.removeprefix('VkPhysicalDevice'), feature), feature)


EXTENSION_NAME_RE = re.compile(r'VK_(?P<ext>[A-Z]+)_(?P<name>.*)')
def ext_name_to_feature_name(ext_name):
    m = EXTENSION_NAME_RE.match(ext_name)
    words = m['name'].split('_')
    for i in range(1, len(words)):
        words[i] = words[i].capitalize()
    name = ''.join(words)

    # Don't prefix EXT or KHR extensions
    if m['ext'] != 'KHR' and m['ext'] != 'EXT':
        name += m['ext']

    return name


@dataclass
class FeatureStruct:
    reqs: Requirements
    c_type: str
    s_type: str
    features: list[str]
    guard: str
    core_ext: str | None = None

    def condition(self, physical_dev):
        conds = []
        if self.reqs.core_version:
            conds.append(physical_dev + '->properties.apiVersion >= ' +
                         self.reqs.core_version.c_vk_version())
        for ext in self.reqs.extensions:
            conds.append(physical_dev + '->supported_extensions.' +
                         ext.name[3:])
        if not conds:
            return None
        return '(' + ' || '.join(conds) + ')'

@dataclass
class FeatureGroup:
    core_ext: str
    features: list[(str, str | None)] = field(default_factory=list)

@dataclass
class ExtensionDeps:
    ext_deps: VkComponentVersion | ExtensionDepExpr | str | None
    features: list[str]

    def c_expr(self, c_version, c_inst_exts, c_dev_features, c_dev_exts, all_exts):
        def c_expr_recur(dep):
            if dep is None:
                return 'true'
            elif isinstance(dep, ExtensionDepExpr):
                args = [c_expr_recur(a) for a in dep.args]
                expr = dep.c_op().join(args)
                return f'({expr})'
            elif isinstance(dep, VkComponentVersion):
                # TODO: Components?
                return f'{c_version} >= ' + dep.version.c_vk_version()
            else:
                # Trim the VK_ off the front
                ext = dep.removeprefix('VK_')
                if all_exts[dep].type == 'device':
                    return f'{c_dev_exts}->{ext}'
                else:
                    return f'{c_inst_exts}->{ext}'

        exprs = [c_expr_recur(self.ext_deps)]
        for f in self.features:
            exprs.append(f'{c_dev_features}->{f}')

        return ' && '.join(exprs)

TEMPLATE_H = Template(COPYRIGHT + """
/* This file generated from ${filename}, don't edit directly. */
#ifndef VK_FEATURES_H
#define VK_FEATURES_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct vk_device_extension_table;
struct vk_instance_extension_table;

struct vk_features {
% for group in feature_groups:
   /* ${group.core_ext} */
% for flag, promo in group.features:
% if promo:
   /* ${flag} was promoted in ${promo} */
% else:
   bool ${flag};
% endif
% endfor

% endfor
};

void
vk_set_physical_device_features(struct vk_features *all_features,
                                const VkPhysicalDeviceFeatures2 *pFeatures);

void
vk_set_physical_device_features_1_0(struct vk_features *all_features,
                                    const VkPhysicalDeviceFeatures *pFeatures);

void
vk_set_device_extensions_for_features(struct vk_device_extension_table *dev_exts,
                                      uint32_t vk_version,
                                      const struct vk_instance_extension_table *inst_exts,
                                      const struct vk_features *features);

#ifdef __cplusplus
}
#endif

#endif
""")

TEMPLATE_C = Template(COPYRIGHT + """
/* This file generated from ${filename}, don't edit directly. */

#include "vk_common_entrypoints.h"
#include "vk_extensions.h"
#include "vk_log.h"
#include "vk_physical_device.h"
#include "vk_physical_device_features.h"
#include "vk_util.h"

static VkResult
check_physical_device_features(struct vk_physical_device *physical_device,
                               const VkPhysicalDeviceFeatures *supported,
                               const VkPhysicalDeviceFeatures *enabled,
                               const char *struct_name)
{
% for flag in pdev_features:
   if (enabled->${flag} && !supported->${flag})
      return vk_errorf(physical_device, VK_ERROR_FEATURE_NOT_PRESENT,
                       "%s.%s not supported", struct_name, "${flag}");
% endfor

   return VK_SUCCESS;
}

VkResult
vk_physical_device_check_device_features(struct vk_physical_device *physical_device,
                                         const VkDeviceCreateInfo *pCreateInfo)
{
   VkPhysicalDevice vk_physical_device =
      vk_physical_device_to_handle(physical_device);

   /* Query the device what kind of features are supported. */
   VkPhysicalDeviceFeatures2 supported_features2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
   };

% for f in feature_structs:
% if f.guard != None:
#ifdef ${f.guard}
% endif
   ${f.c_type} supported_${f.c_type} = { .pNext = NULL };
% if f.guard != None:
#endif
% endif
% endfor

   vk_foreach_struct_const(stype, features, pCreateInfo->pNext) {
      void *supported = NULL;
      switch (stype) {
% for f in feature_structs:
% if f.guard != None:
#ifdef ${f.guard}
% endif
      case ${f.s_type}:
% if f.condition("physical_device") is not None:
         if (!${f.condition("physical_device")})
            break;
% endif

         /* Ignore duplicated structs instead of failing to create the device. */
         if (supported_${f.c_type}.sType != 0) {
            vk_logw(VK_LOG_OBJS(physical_device),
                    "WARNING: Duplicate sType %s in the device creation chain.\\n",
                    vk_StructureType_to_str(stype));
            continue;
         }

         /* Check for cycles in the list */
         if (supported_${f.c_type}.pNext != NULL)
            return VK_ERROR_UNKNOWN;

         supported_${f.c_type}.sType = stype;
         supported = &supported_${f.c_type};
         break;
% if f.guard != None:
#endif
% endif
% endfor
      default:
         break;
      }

      /* Not a feature struct. */
      if (!supported)
         continue;

      __vk_append_struct(&supported_features2, supported);
   }

   physical_device->dispatch_table.GetPhysicalDeviceFeatures2(
      vk_physical_device, &supported_features2);

   if (pCreateInfo->pEnabledFeatures) {
      VkResult result =
        check_physical_device_features(physical_device,
                                       &supported_features2.features,
                                       pCreateInfo->pEnabledFeatures,
                                       "VkPhysicalDeviceFeatures");
      if (result != VK_SUCCESS)
         return result;
   }

   /* Iterate through additional feature structs */
   vk_foreach_struct_const(sType, features, pCreateInfo->pNext) {
      /* Check each feature boolean for given structure. */
      switch (sType) {
      case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2: {
         const VkPhysicalDeviceFeatures2 *features2 = features;
         VkResult result =
            check_physical_device_features(physical_device,
                                           &supported_features2.features,
                                           &features2->features,
                                           "VkPhysicalDeviceFeatures2.features");
         if (result != VK_SUCCESS)
            return result;
        break;
      }
% for f in feature_structs:
% if f.guard != None:
#ifdef ${f.guard}
% endif
      case ${f.s_type}: {
% if f.condition("physical_device") is not None:
         if (!${f.condition("physical_device")})
            break;
% endif
         const ${f.c_type} *a = &supported_${f.c_type};
         const ${f.c_type} *b = features;
% for flag in f.features:
         if (b->${flag} && !a->${flag})
            return vk_errorf(physical_device, VK_ERROR_FEATURE_NOT_PRESENT,
                             "%s.%s not supported", "${f.c_type}", "${flag}");
% endfor
         break;
      }
% if f.guard != None:
#endif
% endif
% endfor
      default:
         break;
      }
   } // for each extension structure
   return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL
vk_common_GetPhysicalDeviceFeatures2(VkPhysicalDevice physicalDevice,
                                     VkPhysicalDeviceFeatures2 *pFeatures)
{
   VK_FROM_HANDLE(vk_physical_device, pdevice, physicalDevice);

% for flag in pdev_features:
   pFeatures->features.${flag} = pdevice->supported_features.${flag};
% endfor

   vk_foreach_struct(sType, ext, pFeatures) {
      switch (sType) {
% for f in feature_structs:
% if f.guard != None:
#ifdef ${f.guard}
% endif
      case ${f.s_type}: {
         ${f.c_type} *features = ext;
% for flag in f.features:
         features->${flag} = pdevice->supported_features.${get_renamed_feature(f.c_type, flag)};
% endfor
         break;
      }

% if f.guard != None:
#endif
% endif
% endfor
      default:
         break;
      }
   }
}

void
vk_set_physical_device_features(struct vk_features *all_features,
                                const VkPhysicalDeviceFeatures2 *pFeatures)
{
   vk_foreach_struct_const(sType, ext, pFeatures) {
      switch (sType) {
      case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2: {
         const VkPhysicalDeviceFeatures2 *features = (const void *) ext;
         vk_set_physical_device_features_1_0(all_features, &features->features);
         break;
      }

% for f in feature_structs:
% if f.guard != None:
#ifdef ${f.guard}
% endif
      case ${f.s_type}: {
         const ${f.c_type} *features = ext;
% for flag in f.features:
         if (features->${flag})
            all_features->${get_renamed_feature(f.c_type, flag)} = true;
% endfor
         break;
      }

% if f.guard != None:
#endif
% endif
% endfor
      default:
         break;
      }
   }
}

void
vk_set_physical_device_features_1_0(struct vk_features *all_features,
                                    const VkPhysicalDeviceFeatures *pFeatures)
{
% for flag in pdev_features:
   if (pFeatures->${flag})
      all_features->${flag} = true;
% endfor
}

void
vk_set_device_extensions_for_features(struct vk_device_extension_table *dev_exts,
                                      uint32_t vk_version,
                                      const struct vk_instance_extension_table *inst_exts,
                                      const struct vk_features *features)
{
    memset(dev_exts, 0, sizeof(*dev_exts));
% for ext, deps in dev_ext_deps.items():

    dev_exts->${ext.removeprefix('VK_')} =
        ${deps.c_expr('vk_version', 'inst_exts', 'features', 'dev_exts', extensions)};
% endfor
}
""")

def get_pdev_features(doc):
    _type = doc.find(".types/type[@name='VkPhysicalDeviceFeatures']")
    if _type is not None:
        flags = []
        for p in _type.findall('./member'):
            assert p.find('./type').text == 'VkBool32'
            flags.append(p.find('./name').text)
        return flags
    return None

def filter_api(elem, api):
    if 'api' not in elem.attrib:
        return True

    return api in elem.attrib['api'].split(',')

VK_VERSION_RE = re.compile(r'VK_\w*VERSION_(?P<maj>\d+)_(?P<min>\d+)')
CORE_STRUCT_RE = re.compile(r'VkPhysicalDeviceVulkan\d+Features')

def get_feature_structs(doc, api, beta):
    feature_structs = OrderedDict()

    required = get_all_required(doc, 'type', api, beta)

    # parse all struct types where structextends VkPhysicalDeviceFeatures2
    for _type in doc.findall('./types/type[@category="struct"]'):
        if _type.attrib.get('structextends') != 'VkPhysicalDeviceFeatures2,VkDeviceCreateInfo':
            continue
        if _type.attrib['name'] not in required:
            continue

        reqs = required[_type.attrib['name']]
        # Skip extensions with a define that isn't a platform define for now
        guard = reqs.guard
        if guard is not None and ((guard != "VK_ENABLE_BETA_EXTENSIONS" or not beta) and
                                 (not guard.startswith("VK_USE_PLATFORM"))):
            continue

        # find Vulkan structure type
        for elem in _type:
            if "STRUCTURE_TYPE" in str(elem.attrib):
                s_type = elem.attrib.get('values')

        # collect a list of feature flags
        flags = []

        for p in _type.findall('./member'):
            if not filter_api(p, api):
                continue

            m_name = p.find('./name').text
            if m_name == 'pNext':
                pass
            elif m_name == 'sType':
                s_type = p.attrib.get('values')
            else:
                assert p.find('./type').text == 'VkBool32'
                flags.append(m_name)

        feature_struct = FeatureStruct(reqs=reqs, c_type=_type.attrib.get('name'), s_type=s_type, features=flags, guard=guard)
        feature_structs[feature_struct.c_type] = feature_struct

    for e in doc.findall('./extensions/extension'):
        for t in e.findall('./require/type'):
            c_type = t.attrib['name']
            if c_type not in feature_structs:
                continue

            # Core features shouldn't be re-defined in extensions
            assert not CORE_STRUCT_RE.match(c_type)

            assert feature_structs[c_type].core_ext is None
            feature_structs[c_type].core_ext = e.attrib['name']

    for f in doc.findall('./feature'):
        m = VK_VERSION_RE.match(f.attrib['name'])
        if not m:
            continue

        # Normalize to VK_VERSION_M_m and get rid of vulkan base component
        core_name = f'VK_VERSION_{m["maj"]}_{m["min"]}'

        for t in f.findall('./require/type'):
            c_type = t.attrib['name']
            if c_type not in feature_structs:
                continue

            if feature_structs[c_type].core_ext is not None:
                continue

            if c_type == 'VkPhysicalDeviceVulkan11Features':
                # This one was a special case because it was actually added
                # in Vulkan 1.2
                feature_structs[c_type].core_ext = 'VK_VERSION_1_1'
            elif c_type in feature_structs:
                feature_structs[c_type].core_ext = core_name

    return feature_structs.values()

def get_feature_structs_from_xml(xml_files, beta, api='vulkan'):
    diagnostics = []

    pdev_features = None
    feature_structs = []

    for filename in xml_files:
        doc = et.parse(filename)
        feature_structs += get_feature_structs(doc, api, beta)
        if not pdev_features:
            pdev_features = get_pdev_features(doc)

    # Now sort the feature structs.  Core versions go first, followed
    # immediately by any structs promoted to core just for that core
    # version.  Then extensions, KHR first then EXT then vendor extensions
    # sorted by prefix.

    def core_ext_order(fs):
        m = VK_VERSION_RE.match(fs.core_ext)
        if m:
            if CORE_STRUCT_RE.match(fs.c_type):
                return [0, m['maj'], m['min'], fs.core_ext]
            else:
                return [1, m['maj'], m['min'], fs.core_ext]
        else:
            return [2, extension_order(fs.core_ext)]

    feature_structs.sort(key=core_ext_order)

    # Now perform some consistency/sanity checks.  In particular, we check
    # the following:
    #
    #   1. If two features have the same name, there is an explicit rename
    #      entry tying them together
    #
    #   2. Every rename entry is used, we don't have any extras
    #
    #   3. Every feature structure has a core version or extension name
    #      assigned to it
    #
    #   4. Every feature promoted to core is in VkPhysicalDeviceVulkanNNFeatures
    #
    # At the same time, we group features into feature groups based on
    # which extension they're tied to (if not in core).

    unused_renames = {**RENAMED_FEATURES}

    features = OrderedDict()

    vk_1_0_group = FeatureGroup(core_ext='VK_VERSION_1_0')
    for flag in pdev_features:
        features[flag] = None
        vk_1_0_group.features.append((flag, None))

    feature_groups = [vk_1_0_group]

    for f in feature_structs:
        if f.core_ext is None:
            diagnostics.append(f'{f.c_type} is not in any core version or extension')

        group = FeatureGroup(core_ext=f.core_ext)

        for flag in f.features:
            renamed_flag = get_renamed_feature(f.c_type, flag)
            if renamed_flag not in features:
                features[renamed_flag] = f
                group.features.append((renamed_flag, None))
            else:
                a = features[renamed_flag].c_type.removeprefix('VkPhysicalDevice')
                b = f.c_type.removeprefix('VkPhysicalDevice')
                if (a, flag) not in RENAMED_FEATURES or (b, flag) not in RENAMED_FEATURES:
                    diagnostics.append(f'{a} and {b} both define {flag}')

                group.features.append((renamed_flag, features[renamed_flag].core_ext))

            unused_renames.pop((f.c_type.removeprefix('VkPhysicalDevice'), flag), None)

        if f.core_ext.startswith('VK_VERSION') \
                and not CORE_STRUCT_RE.match(f.c_type):
            for flag, promo in group.features:
                if promo is None:
                    diagnostics.append(f'Some features of {f.c_type} ' +
                                       f"weren't promoted: {group.features}")
        else:
            feature_groups.append(group)

    for rename in unused_renames:
        diagnostics.append(f'unused rename {rename}')

    assert len(diagnostics) == 0, '\n'.join(diagnostics)

    return pdev_features, feature_structs, feature_groups, features


def ext_deps_exts(dep):
    """Return a list of all extensions in the given dependency tree"""
    if dep is None:
        return []
    elif isinstance(dep, ExtensionDepExpr):
        exts = []
        for a in dep.args:
            exts += ext_deps_exts(a)
        return exts
    elif isinstance(dep, VkComponentVersion):
        return []
    else:
        return [dep]


def get_dev_ext_deps_from_xml(xml_files, beta, feature_groups,
                              all_features, api='vulkan'):
    extensions = {}
    for file in xml_files:
        for ext in get_all_exts_from_xml(file, beta, api):
            assert ext.name not in extensions
            extensions[ext.name] = ext;

    ext_deps = {}
    def add_ext(ext):
        # Don't double-add
        if ext.name in ext_deps:
            return

        # We only care about device extensions
        if ext.type != 'device':
            return

        # Recursively add our dependencies first
        for dep_ext in ext_deps_exts(ext.deps):
            assert dep_ext in extensions, f'{dep_ext} is not a Vulkan extension'
            add_ext(extensions[dep_ext])

        if ext.req_features:
            req_features = [get_renamed_feature(f.struct, f.name)
                            for f in ext.req_features]
        else:
            f = ext_name_to_feature_name(ext.name)
            if f not in all_features:
                feature_groups.append(FeatureGroup(
                    core_ext=ext.name,
                    features=[(f, None)]
                ))
                all_features[f] = None
            req_features = [f]

        ext_deps[ext.name] = ExtensionDeps(
            ext_deps=ext.deps,
            features=req_features
        )

    for ext in extensions.values():
        add_ext(ext)

    return extensions, ext_deps


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--out-c', required=True, help='Output C file.')
    parser.add_argument('--out-h', required=True, help='Output H file.')
    parser.add_argument('--beta', action='store_true',
                        help='Enable beta extensions.')
    parser.add_argument('--xml',
                        help='Vulkan API XML file.',
                        required=True, action='append', dest='xml_files')
    args = parser.parse_args()

    pdev_features, feature_structs, feature_groups, all_features = \
        get_feature_structs_from_xml(args.xml_files, args.beta)

    extensions, dev_ext_deps = \
        get_dev_ext_deps_from_xml(args.xml_files, args.beta,
                                  feature_groups, all_features)

    environment = {
        'filename': os.path.basename(__file__),
        'pdev_features': pdev_features,
        'feature_structs': feature_structs,
        'feature_groups': feature_groups,
        'get_renamed_feature': get_renamed_feature,
        'extensions': extensions,
        'dev_ext_deps': dev_ext_deps,
    }

    try:
        with open(args.out_c, 'w', encoding='utf-8') as f:
            f.write(TEMPLATE_C.render(**environment))
        with open(args.out_h, 'w', encoding='utf-8') as f:
            f.write(TEMPLATE_H.render(**environment))
    except Exception:
        # In the event there's an error, this uses some helpers from mako
        # to print a useful stack trace and prints it, then exits with
        # status 1, if python is run with debug; otherwise it just raises
        # the exception
        print(mako.exceptions.text_error_template().render(), file=sys.stderr)
        sys.exit(1)

if __name__ == '__main__':
    main()
