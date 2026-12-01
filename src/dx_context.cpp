#include "dx/format.hpp"
#include <array>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace dx {
namespace {
constexpr uint32_t TOP = 0xFFFFFFFFu;
constexpr uint32_t HALF = 0x80000000u;
constexpr uint32_t Q1 = 0x40000000u;
constexpr uint32_t Q3 = 0xC0000000u;
constexpr uint32_t LIMIT = 16384u;
using Counts = std::array<std::array<uint16_t, 128>, 129>;

struct Model {
    Counts count{};
    std::array<uint32_t,129> total{};
    uint8_t context = 128;
    Model() {
        for (size_t c=0;c<count.size();++c) {
            count[c].fill(1);
            total[c]=128;
        }
    }
    void observe(uint8_t s) {
        auto& row=count[context];
        ++row[s]; ++total[context];
        if (total[context] >= LIMIT) {
            uint32_t sum=0;
            for (auto& v:row) { v=uint16_t((v+1)/2); sum+=v; }
            total[context]=sum;
        }
        context=s;
    }
    void cumulative(uint8_t s,uint32_t& lo,uint32_t& hi,uint32_t& sum) const {
        lo=0;
        for(unsigned i=0;i<s;++i) lo+=count[context][i];
        hi=lo+count[context][s];
        sum=total[context];
    }
    uint8_t find(uint32_t target,uint32_t& lo,uint32_t& hi,uint32_t& sum) const {
        lo=0; sum=total[context];
        for(unsigned s=0;s<128;++s) {
            hi=lo+count[context][s];
            if(target<hi) return uint8_t(s);
            lo=hi;
        }
        throw std::runtime_error("DXP arithmetic state outside model");
    }
};
struct BitOut {
    std::vector<uint8_t> bytes; uint8_t value=0; unsigned used=0;
    void put(unsigned bit) {
        value=uint8_t((value<<1)|(bit&1));
        if(++used==8){bytes.push_back(value);value=0;used=0;}
    }
    void finish(){if(used){value=uint8_t(value<<(8-used));bytes.push_back(value);used=0;}}
};
struct BitIn {
    const std::vector<uint8_t>& bytes; size_t pos=1; unsigned used=0; uint8_t value=0;
    explicit BitIn(const std::vector<uint8_t>& b):bytes(b){}
    unsigned get(){
        if(!used){ if(pos>=bytes.size()) return 0; value=bytes[pos++]; used=8; }
        unsigned bit=(value>>7)&1; value=uint8_t(value<<1); --used; return bit;
    }
};
}

std::vector<uint8_t> encContextExported(const std::string& input) {
    if(input.empty()) return {};
    Model model; BitOut out;
    uint32_t low=0, high=TOP; uint64_t pending=0;
    auto emit=[&](unsigned bit){
        out.put(bit);
        while(pending){out.put(bit^1u);--pending;}
    };
    for(unsigned char ch:input){
        if(ch>127) throw std::runtime_error("DXP supports ASCII bytes only");
        uint32_t cl, chigh, total; model.cumulative(ch,cl,chigh,total);
        uint64_t range=uint64_t(high)-low+1;
        high=uint32_t(uint64_t(low)+(range*chigh)/total-1);
        low=uint32_t(uint64_t(low)+(range*cl)/total);
        for(;;){
            if(high<HALF) emit(0);
            else if(low>=HALF){emit(1);low-=HALF;high-=HALF;}
            else if(low>=Q1 && high<Q3){++pending;low-=Q1;high-=Q1;}
            else break;
            low<<=1; high=(high<<1)|1u;
        }
        model.observe(ch);
    }
    ++pending;
    emit(low<Q1?0:1);
    out.finish();
    std::vector<uint8_t> result{6};
    result.insert(result.end(),out.bytes.begin(),out.bytes.end());
    return result;
}

std::string decContextExported(const std::vector<uint8_t>& payload,uint64_t count) {
    if(count>uint64_t((std::numeric_limits<size_t>::max)()))
        throw std::runtime_error("DXP output exceeds addressable memory");
    if(count==0){if(payload.size()!=1||payload[0]!=6)throw std::runtime_error("invalid empty DXP payload");return {};}
    if(payload.size()<2||payload[0]!=6) throw std::runtime_error("truncated DXP payload");
    BitIn bits(payload); uint32_t low=0,high=TOP,code=0;
    for(unsigned i=0;i<32;++i) code=(code<<1)|bits.get();
    Model model; std::string output; output.reserve(size_t(count));
    for(uint64_t i=0;i<count;++i){
        uint32_t total=model.total[model.context];
        uint64_t range=uint64_t(high)-low+1;
        uint64_t scaled=((uint64_t(code-low)+1)*total-1)/range;
        uint32_t cl=0,ch=0; uint8_t symbol=model.find(uint32_t(scaled),cl,ch,total);
        high=uint32_t(uint64_t(low)+(range*ch)/total-1);
        low=uint32_t(uint64_t(low)+(range*cl)/total);
        for(;;){
            if(high<HALF){}
            else if(low>=HALF){code-=HALF;low-=HALF;high-=HALF;}
            else if(low>=Q1&&high<Q3){code-=Q1;low-=Q1;high-=Q1;}
            else break;
            low<<=1; high=(high<<1)|1u; code=(code<<1)|bits.get();
        }
        output.push_back(char(symbol)); model.observe(symbol);
    }
    return output;
}
} // namespace dx
