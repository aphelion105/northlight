// Included inside StaticShadow's private decoder. Keep the 64-unit culling
// batches, but upload independent spatial pages with local 16-bit indices.
// A page carries either positions alone or the complete cutout vertex format.
bool splitBuilding(Model& source,size_t cap,size_t staging,std::string& error){
    if(staging>=cap){error="Static building staging exceeds budget";return false;}
    using CellKey=std::tuple<bool,int,int,int>;
    std::map<CellKey,std::vector<const Batch*>> cells;
    for(const auto& b:source.batches){
        const auto center=(b.low+b.high)*.5f;
        const auto& mat=source.materials[b.material];
        auto cell=[](float f){return int(std::floor(f/128.f));};
        cells[{mat.width!=0,cell(center.x),cell(center.y),cell(center.z)}].push_back(&b);
    }
    const size_t count=source.vertices.size();
    std::vector<uint32_t> remap(count,UINT32_MAX),used;
    used.reserve(65535);
    size_t resident=sizeof(Model);
    for(const auto& mask:source.uploadAlpha)resident+=mask->capacity();
    for(const auto& cell:cells){
        const bool textured=std::get<0>(cell.first);
        std::shared_ptr<Model> page;
        std::map<uint32_t,uint32_t> materials;
        Vec3 low,high;
        auto finish=[&]{
            if(!page)return true;
            page->index16=true;page->uploadPrepared=true;
            page->positions.shrink_to_fit();page->vertices.shrink_to_fit();page->uploadIndices16.shrink_to_fit();
            uint64_t revision=hashBytes(HashSeed,page->positions.data(),page->positions.size()*sizeof(Vec3));
            revision=hashBytes(revision,page->vertices.data(),page->vertices.size()*sizeof(Vertex));
            revision=hashBytes(revision,page->uploadIndices16.data(),page->uploadIndices16.size()*sizeof(uint16_t));
            for(const auto& b:page->batches){
                revision=hashBytes(revision,&b.indexCount,sizeof b.indexCount);
                revision=hashBytes(revision,&page->materialKeys[b.material],sizeof(uint64_t));
                const auto lamp=page->materials[b.material].lampLocalId;
                revision=hashBytes(revision,&lamp,sizeof lamp);
            }
            page->contentRevision=revision;
            auto draw=std::make_shared<Model>();draw->key=page->key;draw->index16=true;
            draw->contentRevision=revision;draw->batches=page->batches;draw->materials=page->materials;
            draw->bytes=sizeof(Model)+draw->batches.capacity()*sizeof(Batch)+draw->materials.capacity()*sizeof(NorthlightGI::WorldMaterial);
            page->bytes=sizeof(Model)+page->positions.capacity()*sizeof(Vec3)+page->vertices.capacity()*sizeof(Vertex)+
                page->uploadIndices16.capacity()*sizeof(uint16_t)+page->batches.capacity()*sizeof(Batch)+
                page->materials.capacity()*sizeof(NorthlightGI::WorldMaterial)+page->materialKeys.capacity()*sizeof(uint64_t)+
                page->uploadAlpha.capacity()*sizeof(page->uploadAlpha[0])+draw->bytes+256;
            page->drawModel=std::move(draw);
            resident+=page->bytes+2*sizeof(Model::Page);
            if(resident>cap-staging||source.pages.size()>=2048){error="Static building page budget exceeded";return false;}
            source.pages.push_back({low,high,std::move(page)});
            for(auto i:used)remap[i]=UINT32_MAX;
            used.clear();materials.clear();
            return true;
        };
        for(const auto* b:cell.second){
            for(uint32_t first=0;first<b->indexCount;){
                if(page&&page->uploadIndices16.size()>=65535&&!finish())return false;
                if(!page){
                    page=std::make_shared<Model>();
                    page->key=source.key+"#"+std::to_string(source.pages.size());
                    low={1e30f,1e30f,1e30f};high=-low;
                }
                const auto material=b->material;
                auto entry=materials.emplace(material,uint32_t(materials.size()));
                if(entry.second){
                    page->materials.push_back(source.materials[material]);
                    page->materialKeys.push_back(source.materialKeys[material]);
                    page->uploadAlpha.push_back(source.uploadAlpha[material]);
                }
                Batch batch=*b;batch.material=entry.first->second;
                batch.firstIndex=uint32_t(page->uploadIndices16.size());
                batch.indexCount=std::min(b->indexCount-first,65535u-batch.firstIndex);
                for(uint32_t n=0;n<batch.indexCount;++n){
                    const uint32_t original=source.indices[b->firstIndex+first+n];
                    auto& local=remap[original];
                    if(local==UINT32_MAX){
                        const auto& v=source.vertices[original];
                        local=uint32_t(used.size());used.push_back(original);
                        if(textured)page->vertices.push_back(v);
                        else page->positions.push_back({v.x,v.y,v.z});
                    }
                    page->uploadIndices16.push_back(uint16_t(local));
                }
                page->batches.push_back(batch);low=mn(low,b->low);high=mx(high,b->high);
                first+=batch.indexCount;
            }
        }
        if(!finish())return false;
    }
    if(source.pages.empty()){error="Empty static building";return false;}
    Model result;result.key=source.key;result.pages=std::move(source.pages);result.bytes=resident;
    source=std::move(result);
    return true;
}
