#pragma once
#include <map>
#include <list>

// The shared renderer walks mutable lists by POSITION and sometimes holds a
// position across insertions and erasures of other elements. Use stable nodes.
template<class T> class CAtlList
{
    struct Node;
    using Nodes = std::list<Node>;
    struct Node { T value; typename Nodes::iterator at; };
    Nodes nodes;
    static Node* get(POSITION p) { return static_cast<Node*>(p); }
public:
    CAtlList() = default;
    CAtlList(const CAtlList&) = delete;
    CAtlList& operator=(const CAtlList&) = delete;
    POSITION AddTail(const T& value)
    {
        nodes.push_back({value,{}});
        nodes.back().at = std::prev(nodes.end());
        return &nodes.back();
    }
    void AddTailList(const CAtlList* list)
    {
        for(const auto& n : list->nodes) AddTail(n.value);
    }
    bool IsEmpty() const { return nodes.empty(); }
    size_t GetCount() const { return nodes.size(); }
    POSITION GetHeadPosition() const { return nodes.empty() ? nullptr : const_cast<Node*>(&nodes.front()); }
    POSITION GetTailPosition() const { return nodes.empty() ? nullptr : const_cast<Node*>(&nodes.back()); }
    T& GetNext(POSITION& p) const
    {
        Node* n = get(p);
        auto next = std::next(n->at);
        p = next == nodes.end() ? nullptr : &*next;
        return n->value;
    }
    T& GetPrev(POSITION& p) const
    {
        Node* n = get(p);
        p = n->at == nodes.begin() ? nullptr : &*std::prev(n->at);
        return n->value;
    }
    T& GetAt(POSITION p) const { return get(p)->value; }
    void SetAt(POSITION p, const T& v) { get(p)->value = v; }
    const T& GetHead() const { return nodes.front().value; }
    void RemoveHead() { nodes.pop_front(); }
    void RemoveTail() { nodes.pop_back(); }
    void RemoveAt(POSITION p) { nodes.erase(get(p)->at); }
    void RemoveAll() { nodes.clear(); }
};

template<class T> class CAtlArray
{
    std::vector<T> items;
public:
    T& GetAt(size_t i) { return items[i]; }
    const T& GetAt(size_t i) const { return items[i]; }
    T& operator[](size_t i) { return items[i]; }
    const T& operator[](size_t i) const { return items[i]; }
    size_t GetCount() const { return items.size(); }
    bool IsEmpty() const { return items.empty(); }
    T* GetData() { return items.empty() ? nullptr : items.data(); }
    const T* GetData() const { return items.empty() ? nullptr : items.data(); }
    size_t Add(const T& v) { items.push_back(v); return items.size()-1; }
    bool SetCount(size_t n, int grow = 0)
    {
        if(grow>0) items.reserve(grow);
        items.resize(n);
        return true;
    }
    void InsertAt(size_t i, const T& v) { items.insert(items.begin()+i,v); }
    void RemoveAt(size_t i,size_t n=1) { items.erase(items.begin()+i,items.begin()+i+n); }
    void RemoveAll() { items.clear(); }
    void Copy(const CAtlArray& a) { items=a.items; }
    size_t Append(const CAtlArray& a)
    {
        const size_t n = items.size();
        items.insert(items.end(), a.items.begin(), a.items.end());
        return n;
    }
};
template<class T> struct CStringElementTraits {};
template<class K, class V, class Traits = void> class CAtlMap
{
    struct Entry { V m_value{}; };
    using Tree = std::map<K,Entry>;
    using Node = typename Tree::value_type;
    Tree items;
    POSITION pos(typename Tree::const_iterator i) const { return i==items.end() ? nullptr : const_cast<Node*>(&*i); }
public:
    V& operator[](const K& key) { return items[key].m_value; }
    void SetAt(const K& key,const V& v) { items[key].m_value=v; }
    bool Lookup(const K& key, V& value) const
    {
        auto i = items.find(key);
        if(i==items.end()) return false;
        value=i->second.m_value;
        return true;
    }
    const Entry* Lookup(const K& key) const
    {
        auto i = items.find(key);
        return i==items.end() ? nullptr : &i->second;
    }
    POSITION GetStartPosition() const { return pos(items.begin()); }
    void GetNextAssoc(POSITION& p, K& k, V& v) const
    {
        auto n = static_cast<Node*>(p);
        k = n->first;
        v = n->second.m_value;
        p = pos(items.upper_bound(k));
    }
    size_t GetCount() const { return items.size(); }
    bool IsEmpty() const { return items.empty(); }
    void RemoveKey(const K& key) { items.erase(key); }
    void RemoveAll() { items.clear(); }
};

template<class T> class CAutoVectorPtr
{
    std::unique_ptr<T[]> data;
public:
    bool Allocate(size_t n) { data.reset(new T[n]); return !!data; }
    operator T*() const { return data.get(); }
};
