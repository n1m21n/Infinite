// Row 6.3 bloom on the finished picture, MetalDevice.mm's Bloom() as one compute kernel (vk/VkShaderGen.cpp kBloom):
// a thresholded 13-tap chain down, a tent chain up, added back into the picture. Included by VulkanDevice.cpp inside
// its namespace, after Ctx, Img and the pipeline helpers.

   struct BloomPass
   {
      static constexpr int kLevels = 6;
      Img down[kLevels], up[kLevels], out; // rgba16f, kept in GENERAL
      VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
      VkPipelineLayout layout = VK_NULL_HANDLE;
      VkPipeline pso = VK_NULL_HANDLE;
      VkDescriptorPool pool = VK_NULL_HANDLE;
      VkDescriptorSet sets[2 * kLevels + 2] = {};
      VkSampler smp = VK_NULL_HANDLE;
      int w = 0, h = 0, levels = 0;

      void FreeImages(const Ctx& c)
      {
         for (Img& m : down) FreeImg(c, m);
         for (Img& m : up) FreeImg(c, m);
         FreeImg(c, out);
         w = h = levels = 0;
      }
      void Free(const Ctx& c)
      {
         FreeImages(c);
         if (pso) vkDestroyPipeline(c.dev, pso, nullptr);
         if (layout) vkDestroyPipelineLayout(c.dev, layout, nullptr);
         if (pool) vkDestroyDescriptorPool(c.dev, pool, nullptr);
         if (setLayout) vkDestroyDescriptorSetLayout(c.dev, setLayout, nullptr);
         if (smp) vkDestroySampler(c.dev, smp, nullptr);
         pso = VK_NULL_HANDLE; layout = VK_NULL_HANDLE; pool = VK_NULL_HANDLE; setLayout = VK_NULL_HANDLE; smp = VK_NULL_HANDLE;
      }
      bool Pipeline(const Ctx& c)
      {
         if (pso)
            return true;
         const VkDescriptorSetLayoutBinding b[3] = { { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
                                                     { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
                                                     { 2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr } };
         VkDescriptorSetLayoutCreateInfo li = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
         li.bindingCount = 3; li.pBindings = b;
         if (vkCreateDescriptorSetLayout(c.dev, &li, nullptr, &setLayout) != VK_SUCCESS)
            return false;
         VkPushConstantRange pr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 32 };
         VkPipelineLayoutCreateInfo pl = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
         pl.setLayoutCount = 1; pl.pSetLayouts = &setLayout; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pr;
         if (vkCreatePipelineLayout(c.dev, &pl, nullptr, &layout) != VK_SUCCESS)
            return false;
         const int n = 2 * kLevels + 2;
         const VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * n }, { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, n } };
         VkDescriptorPoolCreateInfo pi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
         pi.maxSets = n; pi.poolSizeCount = 2; pi.pPoolSizes = ps;
         if (vkCreateDescriptorPool(c.dev, &pi, nullptr, &pool) != VK_SUCCESS)
            return false;
         VkDescriptorSetLayout all[2 * kLevels + 2];
         for (auto& l : all) l = setLayout;
         VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
         ai.descriptorPool = pool; ai.descriptorSetCount = n; ai.pSetLayouts = all;
         if (vkAllocateDescriptorSets(c.dev, &ai, sets) != VK_SUCCESS)
            return false;
         VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
         si.magFilter = si.minFilter = VK_FILTER_LINEAR;
         si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
         if (vkCreateSampler(c.dev, &si, nullptr, &smp) != VK_SUCCESS)
            return false;
         VkShaderModule m = Module(c, kVkBloomComp, sizeof(kVkBloomComp));
         VkComputePipelineCreateInfo ci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
         ci.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, "main", nullptr };
         ci.layout = layout;
         vkCreateComputePipelines(c.dev, VK_NULL_HANDLE, 1, &ci, nullptr, &pso);
         vkDestroyShaderModule(c.dev, m, nullptr);
         return pso != VK_NULL_HANDLE;
      }
      // Sizes the pyramid for `pic` and points the sets at it. Call before recording (it may submit its own commands).
      bool Prepare(const Ctx& c, const Img& pic)
      {
         if (!Pipeline(c))
            return false;
         if (pic.w != w || pic.h != h)
         {
            vkDeviceWaitIdle(c.dev);
            FreeImages(c);
            const VkImageUsageFlags use = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            int lw = pic.w, lh = pic.h;
            while (levels < kLevels && std::min(lw, lh) >= 16)
            {
               lw = std::max(1, lw / 2); lh = std::max(1, lh / 2);
               if (!MakeImg(c, lw, lh, VK_FORMAT_R16G16B16A16_SFLOAT, 1, use, down[levels]) ||
                   !MakeImg(c, lw, lh, VK_FORMAT_R16G16B16A16_SFLOAT, 1, use, up[levels]))
                  return false;
               levels++;
            }
            if (!levels || !MakeImg(c, pic.w, pic.h, VK_FORMAT_R16G16B16A16_SFLOAT, 1, use, out))
               return false;
            VkCommandBuffer cb = c.Begin();
            for (int i = 0; i < levels; i++) { ToLayout(cb, down[i], VK_IMAGE_LAYOUT_GENERAL); ToLayout(cb, up[i], VK_IMAGE_LAYOUT_GENERAL); }
            ToLayout(cb, out, VK_IMAGE_LAYOUT_GENERAL);
            if (!c.Submit(cb))
               return false;
            w = pic.w; h = pic.h;
         }
         // set 0: threshold pass, 1..levels-1: down, levels..2 levels-2: up, last: composite
         int s = 0;
         const auto point = [&](const Img& a, VkImageLayout al, const Img& b, VkImageLayout bl, const Img& o) {
            VkDescriptorImageInfo in0 = { smp, a.view, al }, in1 = { smp, b.view, bl }, ou = { VK_NULL_HANDLE, o.view, VK_IMAGE_LAYOUT_GENERAL };
            VkWriteDescriptorSet wr[3] = {};
            for (int i = 0; i < 3; i++)
            {
               wr[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; wr[i].dstSet = sets[s]; wr[i].dstBinding = (uint32_t)i; wr[i].descriptorCount = 1;
               wr[i].descriptorType = i < 2 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
               wr[i].pImageInfo = i == 0 ? &in0 : i == 1 ? &in1 : &ou;
            }
            vkUpdateDescriptorSets(c.dev, 3, wr, 0, nullptr);
            s++;
         };
         const VkImageLayout ro = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, ge = VK_IMAGE_LAYOUT_GENERAL;
         point(pic, ro, pic, ro, down[0]);
         for (int i = 1; i < levels; i++) point(down[i - 1], ge, down[i - 1], ge, down[i]);
         for (int i = levels - 2; i >= 0; i--) point(i == levels - 2 ? down[levels - 1] : up[i + 1], ge, down[i], ge, up[i]);
         point(pic, ro, levels > 1 ? up[0] : down[0], ge, out);
         return true;
      }
      // Records the passes over `pic` (the picture in display values) and writes the result back into it.
      void Record(VkCommandBuffer cb, Img& pic, const engine::Frame& fr)
      {
         ToLayout(cb, pic, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
         vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pso);
         int s = 0;
         const auto pass = [&](const Img& dst, int mode, float a, float b) {
            const float pc[8] = { a, b, 0.0f, 0.0f, (float)mode, 0.0f, 0.0f, 0.0f };
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &sets[s++], 0, nullptr);
            vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), pc);
            vkCmdDispatch(cb, (uint32_t)(dst.w + 7) / 8, (uint32_t)(dst.h + 7) / 8, 1);
            MemBarrier(cb);
         };
         pass(down[0], 0, std::clamp(fr.bloomThreshold, 0.5f, 8.0f), 0.0f);
         for (int i = 1; i < levels; i++) pass(down[i], 1, 0.0f, 0.0f);
         // Radius 0 keeps the finest level (a tight glow), 1 lets the widest through.
         const float mixAmt = 0.15f + 0.8f * std::clamp(fr.bloomRadius, 0.0f, 1.0f);
         for (int i = levels - 2; i >= 0; i--) pass(up[i], 2, 0.0f, mixAmt);
         pass(out, 3, 0.0f, std::clamp(fr.bloom, 0.0f, 1.0f));
         ToLayout(cb, pic, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
         VkImageBlit bl = {};
         bl.srcSubresource = bl.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
         bl.srcOffsets[1] = bl.dstOffsets[1] = { pic.w, pic.h, 1 };
         vkCmdBlitImage(cb, out.img, VK_IMAGE_LAYOUT_GENERAL, pic.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_NEAREST);
      }
   };
