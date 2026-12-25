// Undo and redo for any document made of maps and fields.
//
// A program changes its document only through put() and assign(). Values are replaced, never changed
// in place, so the old value is enough to go back.
#pragma once

#include <chrono>
#include <deque>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace dornix {

class History {
  public:
    virtual ~History() = default;

    // Everything changed while an Edit lives is one step for undo. If an exception ends it, nothing
    // is changed. Steps of a kind that begins with "type" follow each other as one if there is no pause.
    class Edit {
      public:
        explicit Edit(History& history, std::string kind = "edit")
            : history_(history), exceptions_(std::uncaught_exceptions()) {
            history_.begin(std::move(kind));
        }
        ~Edit() { history_.end(std::uncaught_exceptions() > exceptions_); }
        Edit(const Edit&) = delete;
        Edit& operator=(const Edit&) = delete;

      private:
        History& history_;
        int exceptions_;
    };

    // map[key] = value; nothing deletes the key.
    template <typename Map>
    void put(Map& map, const typename Map::key_type& key, std::optional<typename Map::mapped_type> value) {
        const auto found = map.find(key);
        if (found == map.end() ? !value : (value && found->second == *value)) {
            return;
        }
        auto op = std::make_unique<MapChange<Map>>(map, key, std::move(value));
        op->swap();
        group_->ops.push_back(std::move(op));
    }

    template <typename T>
    void assign(T& field, std::type_identity_t<T> value) {
        auto op = std::make_unique<FieldChange<T>>(field, std::move(value));
        op->swap();
        group_->ops.push_back(std::move(op));
    }

    bool undo();
    bool redo();
    bool can_undo() const { return !undo_.empty(); }
    bool can_redo() const { return !redo_.empty(); }
    bool is_modified() const { return state_id() != saved_id_; }
    void mark_saved() { saved_id_ = state_id(); }
    void mark_changed() { saved_id_ = -1; }  // until it is saved, whatever is undone
    void forget_history();
    long edits() const { return edits_; }  // grows with every change, also with undo

    // Where the user is; go() returns there after undo.
    using Spot = std::vector<int>;
    virtual Spot spot() const { return {}; }
    virtual void go(const Spot&) {}
    virtual void changed() {}  // after every change

  private:
    struct Change {
        virtual ~Change() = default;
        virtual void swap() = 0;  // the value here and the value there
    };
    template <typename Map>
    struct MapChange : Change {
        MapChange(Map& m, typename Map::key_type k, std::optional<typename Map::mapped_type> v)
            : map(m), key(std::move(k)), other(std::move(v)) {}
        void swap() override {
            const auto found = map.find(key);
            if (found == map.end()) {
                if (other) {
                    map.emplace(key, std::move(*other));
                }
                other.reset();
            } else if (other) {
                std::swap(found->second, *other);
            } else {
                other.emplace(std::move(found->second));
                map.erase(found);
            }
        }
        Map& map;
        typename Map::key_type key;
        std::optional<typename Map::mapped_type> other;
    };
    template <typename T>
    struct FieldChange : Change {
        FieldChange(T& f, T v) : field(f), other(std::move(v)) {}
        void swap() override { std::swap(field, other); }
        T& field;
        T other;
    };
    struct Group {
        long id;
        std::string kind;
        std::vector<std::unique_ptr<Change>> ops;
        Spot before, after;
        std::chrono::steady_clock::time_point time;
        void back();
        void forth();
    };

    void begin(std::string kind);
    void end(bool failed);
    long state_id() const { return undo_.empty() ? oldest_id_ : undo_.back()->id; }

    std::deque<std::unique_ptr<Group>> undo_;
    std::vector<std::unique_ptr<Group>> redo_;
    std::unique_ptr<Group> group_;
    int depth_ = 0;
    long edits_ = 0;
    long saved_id_ = 0;
    long oldest_id_ = 0;
    long next_id_ = 1;
};

}  // namespace dornix
