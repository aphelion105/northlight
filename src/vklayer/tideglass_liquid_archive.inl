// Both callers hold hostLock while publishing an archive and selecting its window.
NorthlightLiquidArchive::LiquidTiles* tideglassLiquidArchive(Device* dev){
    auto& archive=dev->host.underwaterArchive;
    if(!archive.requested){
        archive.requested=true;
        try {
            const auto path=std::filesystem::path(layerDir).parent_path()/"northlight-liquids-d3d11.bin";
            archive.pending=std::async(std::launch::async,[path]{
                SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                NorthlightLiquidArchive::LiquidTiles tiles;
                const bool opened=tiles.open(path);
                logf("TIDEGLASS liquid archive %s: %ls",opened?"loaded":"unavailable",path.c_str());
                return tiles;
            });
        } catch(const std::exception&){}
        return nullptr;
    }
    if(archive.pending.valid()){
        if(archive.pending.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return nullptr;
        try {archive.tiles=archive.pending.get();} catch(const std::exception&){return nullptr;}
    }
    return &archive.tiles;
}
