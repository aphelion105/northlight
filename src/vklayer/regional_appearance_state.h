#pragma once

#include "../sky/grade_lut_binding.h"

struct StockAppearance {
    std::mutex lock;
    bool supported=false,logged=false;
    unsigned uploads=0;
    NorthlightGradeLut::Requests requests;
    NorthlightGradeLut::Worker worker;
};
