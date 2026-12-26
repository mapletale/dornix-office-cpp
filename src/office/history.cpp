#include "history.h"

namespace dornix {

namespace {
constexpr size_t kLimit = 1000;
}

void History::Group::back() {
    for (size_t i = ops.size(); i-- > 0;) {
        ops[i]->swap();
    }
}

void History::Group::forth() {
    for (const auto& op : ops) {
        op->swap();
    }
}

void History::begin(std::string kind) {
    if (depth_++ == 0) {
        group_ = std::make_unique<Group>();
        group_->id = next_id_;
        group_->kind = std::move(kind);
        group_->before = spot();
        group_->time = std::chrono::steady_clock::now();
    }
}

void History::end(bool failed) {
    if (--depth_ > 0) {
        return;
    }
    auto group = std::move(group_);
    if (failed) {
        group->back();
        group->ops.clear();
    }
    if (!group->ops.empty()) {
        Group* last = undo_.empty() ? nullptr : undo_.back().get();
        const auto now = std::chrono::steady_clock::now();
        if (last != nullptr && group->kind.starts_with("type") && last->kind == group->kind &&
            redo_.empty() && saved_id_ != last->id && now - last->time < std::chrono::seconds(2)) {
            for (auto& op : group->ops) {
                last->ops.push_back(std::move(op));
            }
            last->after = spot();
            last->time = now;
        } else {
            group->after = spot();
            ++next_id_;
            undo_.push_back(std::move(group));
            redo_.clear();
            if (undo_.size() > kLimit) {
                oldest_id_ = undo_.front()->id;
                undo_.pop_front();
            }
        }
    }
    ++edits_;
    changed();
}

void History::forget_history() {
    undo_.clear();
    redo_.clear();
    saved_id_ = oldest_id_ = 0;
}

bool History::undo() {
    if (undo_.empty()) {
        return false;
    }
    auto group = std::move(undo_.back());
    undo_.pop_back();
    group->back();
    ++edits_;
    changed();
    go(group->before);
    redo_.push_back(std::move(group));
    return true;
}

bool History::redo() {
    if (redo_.empty()) {
        return false;
    }
    auto group = std::move(redo_.back());
    redo_.pop_back();
    group->forth();
    ++edits_;
    changed();
    go(group->after);
    undo_.push_back(std::move(group));
    return true;
}

}  // namespace dornix
