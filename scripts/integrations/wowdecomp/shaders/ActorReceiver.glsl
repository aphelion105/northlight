// Keep the ranges and rows in sync with vulkan_native_receivers.h and ao_actor_receiver.h.
uint packedNativeReceiver(uint stencil) {
    if (stencil < 16u || (stencil & 15u) > 1u) return 0u;
    uint index = (stencil >> 4u) * 2u + (stencil & 1u);
    return uint(regs.c[119u + index / 4u][index % 4u]);
}

uint unwrapNativeReceiver(uint stencil) {
    uint packed = packedNativeReceiver(stencil);
    return packed == 0u ? stencil : packed & 255u;
}

int rawActorReceiverIndex(uint stencil) {
    uint bank = stencil >> 4u;
    uint grade = stencil & 15u;
    if (bank == 0u) return -1;
    if (grade == 3u) return int(bank) - 1;
    if (grade == 2u && bank != 10u) return 14 + int(bank) - int(bank > 10u);
    return -1;
}

int actorReceiverIndex(uint stencil) { return rawActorReceiverIndex(unwrapNativeReceiver(stencil)); }

uint originalReceiver(uint stencil) {
    stencil = unwrapNativeReceiver(stencil);
    int index = rawActorReceiverIndex(stencil);
    return index < 0 ? stencil : uint(regs.c[111 + index / 4][index % 4]);
}
