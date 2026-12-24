#pragma once
#include <QByteArray>
#include <algorithm>
#include <atomic>
#include <climits>
#include <cstring>
#include <map>
#include <pluginterfaces/vst/ivsthostapplication.h>
#include <string>
#include <variant>

namespace fw::vst {
namespace {
using namespace Steinberg;
using namespace Steinberg::Vst;
// Unlike the borrowed process interfaces, a component may retain a message
// or its attributes across several calls to the editor.
template <class Derived, class Interface, const char* iid> struct Owned : Interface {
    std::atomic<uint32> refs{1};
    tresult queryInterface(const TUID id, void** out) override {
        if (!out)
            return kInvalidArgument;
        *out = nullptr;
        if (std::memcmp(id, iid, 16) && std::memcmp(id, FUnknown_iid, 16))
            return kNoInterface;
        *out = static_cast<Interface*>(this);
        addRef();
        return kResultOk;
    }
    uint32 addRef() override { return ++refs; }
    uint32 release() override {
        auto n = --refs;
        if (!n)
            delete static_cast<Derived*>(this);
        return n;
    }
};
struct Attributes final : Owned<Attributes, IAttributeList, IAttributeList_iid> {
    using Text = std::basic_string<TChar>;
    using Value = std::variant<int64, double, Text, QByteArray>;
    std::map<std::string, Value, std::less<>> items;
    template <class T> const T* find(AttrID id) const {
        if (!id)
            return nullptr;
        auto it = items.find(id);
        return it == items.end() ? nullptr : std::get_if<T>(&it->second);
    }
    tresult setInt(AttrID id, int64 v) override {
        if (!id)
            return kInvalidArgument;
        items[id] = v;
        return kResultOk;
    }
    tresult getInt(AttrID id, int64& v) override {
        auto ptr = find<int64>(id);
        if (!ptr)
            return kResultFalse;
        v = *ptr;
        return kResultOk;
    }
    tresult setFloat(AttrID id, double v) override {
        if (!id)
            return kInvalidArgument;
        items[id] = v;
        return kResultOk;
    }
    tresult getFloat(AttrID id, double& v) override {
        auto ptr = find<double>(id);
        if (!ptr)
            return kResultFalse;
        v = *ptr;
        return kResultOk;
    }
    tresult setString(AttrID id, const TChar* v) override {
        if (!id || !v)
            return kInvalidArgument;
        items[id] = Text(v);
        return kResultOk;
    }
    tresult getString(AttrID id, TChar* v, uint32 bytes) override {
        auto text = find<Text>(id);
        if (!text)
            return kResultFalse;
        if (!v || bytes < sizeof(TChar))
            return kInvalidArgument;
        auto n = std::min(text->size(), bytes / sizeof(TChar) - 1);
        std::copy_n(text->data(), n, v);
        v[n] = 0;
        return kResultOk;
    }
    tresult setBinary(AttrID id, const void* ptr, uint32 bytes) override {
        if (!id || (!ptr && bytes) || bytes > INT_MAX)
            return kInvalidArgument;
        items[id] = QByteArray(static_cast<const char*>(ptr), int(bytes));
        return kResultOk;
    }
    tresult getBinary(AttrID id, const void*& v, uint32& bytes) override {
        auto data = find<QByteArray>(id);
        if (!data)
            return kResultFalse;
        bytes = data->size();
        v = data->constData();
        return kResultOk;
    }
};
struct Message final : Owned<Message, IMessage, IMessage_iid> {
    Attributes* attributes = new Attributes;
    std::string name;
    ~Message() { attributes->release(); }
    FIDString getMessageID() override { return name.c_str(); }
    void setMessageID(FIDString id) override { name = id ? id : ""; }
    IAttributeList* getAttributes() override { return attributes; }
};
inline tresult createInstance(TUID cid, TUID iid, void** out) {
    if (!out)
        return kInvalidArgument;
    *out = nullptr;
    if (!std::memcmp(cid, IMessage_iid, 16) &&
        (!std::memcmp(iid, IMessage_iid, 16) || !std::memcmp(iid, FUnknown_iid, 16)))
        *out = static_cast<IMessage*>(new Message);
    else if (!std::memcmp(cid, IAttributeList_iid, 16) &&
             (!std::memcmp(iid, IAttributeList_iid, 16) || !std::memcmp(iid, FUnknown_iid, 16)))
        *out = static_cast<IAttributeList*>(new Attributes);
    return *out ? kResultOk : kNoInterface;
}
} // namespace
} // namespace fw::vst
