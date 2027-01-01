// Hardware ray tracing structures (VK_KHR_acceleration_structure), built on the GPU: one bottom level structure per
// mesh over the path tracer's shared vertex and index streams, and one top level structure with an entry per drawn
// object (so copies of a scatter cost an entry, not their triangles). Included by VulkanDevice.cpp inside its
// namespace, after Ctx, Buf and the buffer helpers.

   struct Accel
   {
      VkAccelerationStructureKHR as = VK_NULL_HANDLE;
      Buf store;
      VkDeviceAddress addr = 0;
   };
   void FreeAccel(const Ctx& c, Accel& a)
   {
      if (a.as) c.destroyAS(c.dev, a.as, nullptr);
      FreeBuf(c, a.store);
      a = Accel{};
   }
   // A mesh's place in the shared streams: its first index and how many triangles it has (0 = none, no structure).
   struct BlasRange { uint32_t firstIndex = 0, tris = 0; };

   bool MakeAccel(const Ctx& c, VkAccelerationStructureTypeKHR type, VkDeviceSize size, Accel& a)
   {
      if (!MakeBuf(c, size, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, a.store,
                   Heap::Device))
         return false;
      VkAccelerationStructureCreateInfoKHR ci = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR };
      ci.buffer = a.store.buf; ci.size = size; ci.type = type;
      if (c.createAS(c.dev, &ci, nullptr, &a.as) != VK_SUCCESS)
         return false;
      VkAccelerationStructureDeviceAddressInfoKHR ai = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR };
      ai.accelerationStructure = a.as;
      a.addr = c.addressAS(c.dev, &ai);
      return true;
   }

   // Replaces `out` with one structure per range over `vtx` (pos + normal, stride 24, `verts` of them) and `idx`.
   bool BuildBlas(const Ctx& c, const Buf& vtx, uint32_t verts, const Buf& idx, const std::vector<BlasRange>& ranges,
                  std::vector<Accel>& out)
   {
      for (Accel& a : out) FreeAccel(c, a);
      out.assign(ranges.size(), Accel{});
      std::vector<VkAccelerationStructureGeometryKHR> geo(ranges.size());
      std::vector<VkAccelerationStructureBuildGeometryInfoKHR> info(ranges.size());
      std::vector<VkDeviceSize> scratch(ranges.size(), 0);
      VkDeviceSize most = 0;
      for (size_t m = 0; m < ranges.size(); m++)
      {
         if (!ranges[m].tris)
            continue;
         VkAccelerationStructureGeometryKHR& g = geo[m];
         g = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR };
         g.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
         g.flags = VK_GEOMETRY_OPAQUE_BIT_KHR; // cut-outs are handled by stepping past them, as the compute BVH
         g.geometry.triangles = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR };
         g.geometry.triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
         g.geometry.triangles.vertexData.deviceAddress = Address(c, vtx);
         g.geometry.triangles.vertexStride = 24;
         g.geometry.triangles.maxVertex = verts ? verts - 1 : 0;
         g.geometry.triangles.indexType = VK_INDEX_TYPE_UINT32;
         g.geometry.triangles.indexData.deviceAddress = Address(c, idx) + (VkDeviceAddress)ranges[m].firstIndex * 4;
         VkAccelerationStructureBuildGeometryInfoKHR& b = info[m];
         b = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR };
         b.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
         b.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
         b.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
         b.geometryCount = 1; b.pGeometries = &g;
         VkAccelerationStructureBuildSizesInfoKHR sz = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
         c.sizeAS(c.dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &b, &ranges[m].tris, &sz);
         if (!MakeAccel(c, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, sz.accelerationStructureSize, out[m]))
            return false;
         b.dstAccelerationStructure = out[m].as;
         most = std::max(most, sz.buildScratchSize);
      }
      if (!most)
         return true;
      Buf sb;
      if (!MakeBuf(c, most + c.scratchAlign, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, sb, Heap::Device))
         return false;
      const VkDeviceAddress sa = (Address(c, sb) + c.scratchAlign - 1) / c.scratchAlign * c.scratchAlign;
      // One build at a time in one scratch buffer, in batches of about two million triangles a submission.
      VkCommandBuffer cb = c.Begin();
      uint64_t queued = 0;
      bool ok = true;
      for (size_t m = 0; m < ranges.size() && ok; m++)
      {
         if (!ranges[m].tris)
            continue;
         info[m].scratchData.deviceAddress = sa;
         const VkAccelerationStructureBuildRangeInfoKHR r = { ranges[m].tris, 0, 0, 0 };
         const VkAccelerationStructureBuildRangeInfoKHR* pr = &r;
         c.buildAS(cb, 1, &info[m], &pr);
         MemBarrier(cb);
         queued += ranges[m].tris;
         if (queued > 2000000)
         {
            ok = c.Submit(cb);
            cb = c.Begin();
            queued = 0;
         }
      }
      ok = c.Submit(cb) && ok;
      FreeBuf(c, sb);
      return ok;
   }

   // The top level structure over `items` (VkAccelerationStructureInstanceKHR), rebuilt whole; its buffers are kept
   // and only grow.
   struct Tlas
   {
      Accel as;
      Buf items, scratch;
      VkDeviceSize cap = 0;
   };
   void FreeTlas(const Ctx& c, Tlas& t)
   {
      FreeAccel(c, t.as);
      FreeBuf(c, t.items);
      FreeBuf(c, t.scratch);
      t.cap = 0;
   }
   bool BuildTlas(const Ctx& c, const std::vector<VkAccelerationStructureInstanceKHR>& items, Tlas& t)
   {
      const uint32_t n = (uint32_t)items.size();
      VkAccelerationStructureGeometryKHR g = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR };
      g.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
      g.geometry.instances = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR };
      VkAccelerationStructureBuildGeometryInfoKHR b = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR };
      b.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
      b.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
      b.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
      b.geometryCount = 1; b.pGeometries = &g;
      if (n > t.cap || !t.as.as)
      {
         vkDeviceWaitIdle(c.dev);
         FreeTlas(c, t);
         const uint32_t cap = std::max(n + n / 2, 64u);
         VkAccelerationStructureBuildSizesInfoKHR sz = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
         c.sizeAS(c.dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &b, &cap, &sz);
         if (!MakeAccel(c, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, sz.accelerationStructureSize, t.as) ||
             !MakeBuf(c, (VkDeviceSize)cap * sizeof(VkAccelerationStructureInstanceKHR),
                      VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, t.items) ||
             !MakeBuf(c, sz.buildScratchSize + c.scratchAlign, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                      t.scratch, Heap::Device))
            return false;
         t.cap = cap;
      }
      if (n) std::memcpy(t.items.map, items.data(), (size_t)n * sizeof(VkAccelerationStructureInstanceKHR));
      g.geometry.instances.data.deviceAddress = Address(c, t.items);
      b.dstAccelerationStructure = t.as.as;
      b.scratchData.deviceAddress = (Address(c, t.scratch) + c.scratchAlign - 1) / c.scratchAlign * c.scratchAlign;
      const VkAccelerationStructureBuildRangeInfoKHR r = { n, 0, 0, 0 };
      const VkAccelerationStructureBuildRangeInfoKHR* pr = &r;
      VkCommandBuffer cb = c.Begin();
      c.buildAS(cb, 1, &b, &pr);
      MemBarrier(cb);
      return c.Submit(cb);
   }
