// The history of changes of one opened Definition File: every command that
// changes the DF leaves an entry with the time, the command name, a plain
// description, its parameters and the states before and after (undo and redo
// restore them); one script run is one entry. Saving the DF is an entry too,
// so the list shows where the file was saved. The current position in the
// list defines what "modified" means: changes after the last save entry.
#pragma once

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "arinc661/core/model.h"
#include "arinc661/editor/export.h"
#include "arinc661/editor/value.h"

namespace arinc661::editor {

enum class EntryKind : std::uint8_t { Change, Script, Save };

[[nodiscard]] ARINC661_EDITOR_API std::string_view entryKindName(EntryKind kind);

struct HistoryEntry {
    std::ptrdiff_t index{-1}; // 0-based position in the list
    std::chrono::system_clock::time_point time{};
    EntryKind kind{EntryKind::Change};
    std::string command;       // "widget.add", "script", "df.save"
    std::string description;   // "виджет 25 переехал в слой 3"
    Value params;              // the arguments of the command
    LayerId layer{0};          // the layer the change concerns (0: several or none)
    std::vector<Layer> before; // the layers of the document before the change (Change/Script)
    std::vector<Layer> after;  // the layers of the document after the change

    [[nodiscard]] bool restores() const { return kind != EntryKind::Save && !after.empty(); }
    [[nodiscard]] Value toJson() const;
};

/// Whether two snapshots of a document describe the same content.
[[nodiscard]] ARINC661_EDITOR_API bool sameLayers(const std::vector<Layer>& a, const std::vector<Layer>& b);

class ARINC661_EDITOR_API History {
public:
    /// Position before the first entry: the document as it was opened.
    static constexpr std::ptrdiff_t kStart = -1;

    /// Forgets everything (another file was opened): the document is as saved.
    void clear();
    /// A new document that was never saved starts out modified.
    void markUnsaved();

    [[nodiscard]] std::ptrdiff_t position() const { return position_; }
    [[nodiscard]] std::size_t size() const { return entries_.size(); }
    [[nodiscard]] bool empty() const { return entries_.empty(); }
    /// Changes after the last save entry (the "*" of the tab).
    [[nodiscard]] bool modified() const { return position_ != lastSave_; }
    [[nodiscard]] bool canUndo() const { return position_ > 0 && !pending_; }
    [[nodiscard]] bool canRedo() const { return position_ < static_cast<std::ptrdiff_t>(entries_.size()) && !pending_; }
    [[nodiscard]] const std::vector<HistoryEntry>& entries() const { return entries_; }
    [[nodiscard]] bool hasPending() const { return pending_.has_value(); }
    [[nodiscard]] const HistoryEntry* pending() const { return pending_ ? &*pending_ : nullptr; }
    [[nodiscard]] std::size_t maxEntries() const { return maxEntries_; }
    void setMaxEntries(std::size_t max) { maxEntries_ = max; }

    /// Opens an entry whose `before` is the state before the change; the caller
    /// makes the change, then commit() or rollback() follows. Navigation is
    /// refused while an entry is open.
    void begin(HistoryEntry entry);
    /// Ends the change with the state `after`: the entry is pushed onto the
    /// list and becomes the current one. Returns its index.
    std::ptrdiff_t commit(std::vector<Layer> after);
    /// The change is dropped (nothing happened or it failed).
    void rollback();

    // --- navigation: each returns the layers to put back (nullptr: nothing to restore) ---
    const std::vector<Layer>* undo();
    const std::vector<Layer>* redo();
    /// Goes to the state after entry `index` (kStart: as opened).
    const std::vector<Layer>* goTo(std::ptrdiff_t index);

    /// Records a save: an entry without states; the document is no longer modified.
    std::ptrdiff_t markSaved(std::string command, std::string description, Value params);

    /// {entries: [{index, time, command, kind, description, layer, modifies}], position, current, modified}
    [[nodiscard]] Value toJson() const;

    /// "HH:MM:SS" of a time point (local time).
    [[nodiscard]] static std::string clockText(std::chrono::system_clock::time_point time);

private:
    void truncateRedo();
    /// The state of the document after `count` entries were applied.
    [[nodiscard]] const std::vector<Layer>* stateAfter(std::ptrdiff_t count) const;

    std::vector<HistoryEntry> entries_;
    std::optional<HistoryEntry> pending_;
    std::ptrdiff_t position_{0}; // entries_[0 .. position_) are applied
    std::ptrdiff_t lastSave_{0}; // position at the last save
    std::size_t maxEntries_{200};
};

} // namespace arinc661::editor
