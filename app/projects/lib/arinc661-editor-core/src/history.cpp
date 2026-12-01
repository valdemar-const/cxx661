#include "arinc661/editor/history.h"

#include <algorithm>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace arinc661::editor {

std::string_view entryKindName(EntryKind kind)
{
    switch (kind) {
    case EntryKind::Change: return "change";
    case EntryKind::Script: return "script";
    case EntryKind::Save: return "save";
    }
    return "change";
}

namespace {

bool sameWidget(const Widget& a, const Widget& b)
{
    if (a.id != b.id || a.type != b.type || a.name != b.name || a.props.size() != b.props.size() ||
        a.children.size() != b.children.size() || a.extraXml != b.extraXml) {
        return false;
    }
    for (std::size_t i = 0; i < a.props.size(); ++i) {
        if (a.props[i].name != b.props[i].name || a.props[i].raw != b.props[i].raw) return false;
        if (a.props[i].value.empty() != b.props[i].value.empty()) return false;
        if (!a.props[i].value.empty() && !(a.props[i].value == b.props[i].value)) return false;
    }
    for (std::size_t i = 0; i < a.children.size(); ++i) {
        if (!sameWidget(a.children[i], b.children[i])) return false;
    }
    return true;
}

bool sameLayer(const Layer& a, const Layer& b)
{
    if (a.id != b.id || a.name != b.name || a.context != b.context || a.appliId != b.appliId || a.width != b.width ||
        a.height != b.height || a.props.size() != b.props.size() || a.widgets.size() != b.widgets.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.props.size(); ++i) {
        if (a.props[i].name != b.props[i].name || a.props[i].raw != b.props[i].raw) return false;
    }
    for (std::size_t i = 0; i < a.widgets.size(); ++i) {
        if (!sameWidget(a.widgets[i], b.widgets[i])) return false;
    }
    return true;
}

std::string isoTime(std::chrono::system_clock::time_point time)
{
    const std::time_t t = std::chrono::system_clock::to_time_t(time);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    std::ostringstream out;
    out << std::put_time(&tm, "%Y-%m-%d %H:%M:%S");
    return out.str();
}

} // namespace

bool sameLayers(const std::vector<Layer>& a, const std::vector<Layer>& b)
{
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (!sameLayer(a[i], b[i])) return false;
    }
    return true;
}

Value HistoryEntry::toJson() const
{
    Value out = Value::object();
    out["index"] = index;
    out["time"] = isoTime(time);
    out["command"] = command;
    out["kind"] = std::string(entryKindName(kind));
    out["description"] = description;
    out["layer"] = layer;
    out["modifies"] = kind != EntryKind::Save;
    out["params"] = params.is_null() ? Value::object() : params;
    return out;
}

void History::clear()
{
    entries_.clear();
    stash_.clear();
    pending_.reset();
    position_ = 0;
    lastSave_ = 0;
}

void History::markUnsaved()
{
    clear();
    lastSave_ = -1;
}

void History::truncateRedo()
{
    if (position_ < static_cast<std::ptrdiff_t>(entries_.size())) {
        // a running script may have to give the branch back: keep it apart
        if (preserveRedo_) {
            stash_.insert(stash_.end(), std::make_move_iterator(entries_.begin() + position_), std::make_move_iterator(entries_.end()));
        }
        entries_.resize(static_cast<std::size_t>(position_));
    }
}

void History::renumber()
{
    for (std::size_t i = 0; i < entries_.size(); ++i) entries_[i].index = static_cast<std::ptrdiff_t>(i);
}

const std::vector<Layer>* History::stateAfter(std::ptrdiff_t count) const
{
    for (std::ptrdiff_t i = count - 1; i >= 0; --i) {
        if (entries_[static_cast<std::size_t>(i)].restores()) return &entries_[static_cast<std::size_t>(i)].after;
    }
    // before the first restoring entry: the state it was opened in
    for (const HistoryEntry& e : entries_) {
        if (e.restores()) return &e.before;
    }
    return nullptr;
}

void History::begin(HistoryEntry entry)
{
    entry.index = static_cast<std::ptrdiff_t>(entries_.size());
    entry.time = std::chrono::system_clock::now();
    pending_ = std::move(entry);
}

std::ptrdiff_t History::commit(std::vector<Layer> after)
{
    if (!pending_) return -1;
    truncateRedo();
    HistoryEntry& entry = *pending_;
    entry.after = std::move(after);
    entry.index = static_cast<std::ptrdiff_t>(entries_.size());
    entry.run = run_;
    entries_.push_back(std::move(entry));
    pending_.reset();
    position_ = static_cast<std::ptrdiff_t>(entries_.size());
    // a bounded list keeps the recent entries (the oldest states are dropped)
    while (entries_.size() > maxEntries_ && entries_.size() > 1) {
        entries_.erase(entries_.begin());
        --position_;
        if (lastSave_ > 0) --lastSave_;
        for (HistoryEntry& e : entries_) --e.index;
    }
    return position_ - 1;
}

void History::rollback()
{
    pending_.reset();
}

const std::vector<Layer>* History::undo()
{
    if (!canUndo()) return nullptr;
    --position_;
    return stateAfter(position_);
}

const std::vector<Layer>* History::redo()
{
    if (!canRedo()) return nullptr;
    ++position_;
    return stateAfter(position_);
}

const std::vector<Layer>* History::goTo(std::ptrdiff_t index)
{
    if (pending_ || index < kStart || index >= static_cast<std::ptrdiff_t>(entries_.size())) return nullptr;
    position_ = index + 1;
    return stateAfter(position_);
}

std::ptrdiff_t History::markSaved(std::string command, std::string description, Value params)
{
    truncateRedo();
    HistoryEntry entry;
    entry.kind = EntryKind::Save;
    entry.command = std::move(command);
    entry.description = std::move(description);
    entry.params = std::move(params);
    entry.index = static_cast<std::ptrdiff_t>(entries_.size());
    entry.time = std::chrono::system_clock::now();
    entry.run = run_;
    entries_.push_back(std::move(entry));
    position_ = static_cast<std::ptrdiff_t>(entries_.size());
    lastSave_ = position_;
    return position_ - 1;
}

std::vector<std::ptrdiff_t> History::entriesOfRun(int run) const
{
    std::vector<std::ptrdiff_t> out;
    for (const HistoryEntry& e : entries_) {
        if (run != 0 && e.run == run) out.push_back(e.index);
    }
    return out;
}

const std::vector<Layer>* History::rollbackRun(int run, std::ptrdiff_t position)
{
    // a save of the run wrote the partial state to the file: the document differs from it afterwards
    const bool runSaved = std::any_of(entries_.begin(), entries_.end(), [run](const HistoryEntry& e) { return e.run == run && e.kind == EntryKind::Save; });
    if (run != 0) {
        std::erase_if(entries_, [run](const HistoryEntry& e) { return e.run == run; });
    }
    // the redo branch the run pushed over comes back when nothing else replaced it
    if (!stash_.empty()) {
        if (position_ == static_cast<std::ptrdiff_t>(entries_.size())) {
            entries_.insert(entries_.end(), std::make_move_iterator(stash_.begin()), std::make_move_iterator(stash_.end()));
        }
        stash_.clear();
    }
    renumber();
    position_ = std::clamp(position, std::ptrdiff_t{0}, static_cast<std::ptrdiff_t>(entries_.size()));
    if (runSaved) {
        lastSave_ = -1;
    } else {
        lastSave_ = std::clamp(lastSave_, std::ptrdiff_t{-1}, static_cast<std::ptrdiff_t>(entries_.size()));
    }
    return stateAfter(position_);
}

std::string History::clockText(std::chrono::system_clock::time_point time)
{
    const std::time_t t = std::chrono::system_clock::to_time_t(time);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    std::ostringstream out;
    out << std::put_time(&tm, "%H:%M:%S");
    return out.str();
}

Value History::toJson() const
{
    Value out = Value::object();
    JsonArray entries;
    for (const HistoryEntry& e : entries_) entries.push_back(e.toJson());
    out["entries"] = entries;
    out["position"] = position_;
    out["current"] = position_ > 0 ? Value(position_ - 1) : Value(nullptr);
    out["modified"] = modified();
    out["can_undo"] = canUndo();
    out["can_redo"] = canRedo();
    return out;
}

} // namespace arinc661::editor
