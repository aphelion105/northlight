// Hold hostLock while publishing an archive and selecting its window.
NorthlightLiquidArchive::LiquidTiles* tideglassLiquidArchive(Device* dev){
    auto& archive=dev->host.underwaterArchive;
    const bool ready=archive.opening.poll(archive.tiles,GetTickCount64(),[]{
        const auto path=std::filesystem::path(layerDir).parent_path()/"northlight-liquids-d3d11.bin";
        return std::async(std::launch::async,[path]{
            SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
            NorthlightLiquidArchive::LiquidTiles tiles;
            const bool opened=tiles.open(path);
            logf("TIDEGLASS liquid archive %s: %ls",opened?"loaded":"unavailable",path.c_str());
            return tiles;
        });
    });
    return ready?&archive.tiles:nullptr;
}
