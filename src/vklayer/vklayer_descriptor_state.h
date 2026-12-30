#pragma once

// Client allocations only. A pool reset visits just that pool, and a single
// free fills the vacated slot with its last member. Protected by objectLock.
struct DescriptorLifetime {
    struct Owner {VkDescriptorPool pool;size_t index;};
    bool incomplete=false; // A driver allocation outlived failure to allocate tracking metadata.
    std::unordered_map<VkDescriptorSet,Owner> owners;
    std::unordered_map<VkDescriptorPool,std::vector<VkDescriptorSet>> pools;
};
