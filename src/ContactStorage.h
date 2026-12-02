#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

// Sorted inline storage for the bounded Win32 pointer contact stream.
// Insertion fails without modifying existing contacts when capacity is reached.
namespace Contacts {
inline constexpr std::size_t capacity = 16;
template<class T>
class Map {
    using Entry=std::pair<std::uint32_t,T>;
    std::array<Entry,capacity> data{};
    std::size_t count=0;
public:
    using iterator=Entry*;
    using const_iterator=const Entry*;
    iterator begin() noexcept {return data.data();}
    iterator end() noexcept {return begin()+count;}
    const_iterator begin() const noexcept {return data.data();}
    const_iterator end() const noexcept {return begin()+count;}
    std::size_t size() const noexcept {return count;}
    bool empty() const noexcept {return count==0;}
    void clear() noexcept {while(count) data[--count]=Entry{};}
    iterator find(std::uint32_t id) noexcept {
        for(auto it=begin();it!=end();++it) if(it->first==id) return it;
        return end();
    }
    const_iterator find(std::uint32_t id) const noexcept {
        for(auto it=begin();it!=end();++it) if(it->first==id) return it;
        return end();
    }
    bool contains(std::uint32_t id) const noexcept {return find(id)!=end();}
    bool put(std::uint32_t id,T value) noexcept {
        auto it=find(id);
        if(it!=end()) {it->second=std::move(value);return true;}
        if(count==capacity) return false;
        std::size_t i=count;
        while(i && data[i-1].first>id) {data[i]=std::move(data[i-1]);--i;}
        data[i]={id,std::move(value)};++count;return true;
    }
    void erase(iterator it) noexcept {
        if(it==end()) return;
        for(auto next=it+1;next!=end();++it,++next) *it=std::move(*next);
        data[--count]=Entry{};
    }
    void erase(std::uint32_t id) noexcept {erase(find(id));}
};
class Set {
    Map<bool> values;
public:
    bool insert(std::uint32_t id) noexcept {return values.put(id,true);}
    bool contains(std::uint32_t id) const noexcept {return values.contains(id);}
    bool empty() const noexcept {return values.empty();}
    void clear() noexcept {values.clear();}
    void erase(std::uint32_t id) noexcept {values.erase(id);}
};
}
