#pragma once

#include <limits>
#include <optional>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace jgt::core::detail {

// Build a DOM only as SAX accepts each token. An open child keeps its parent
// unchanged, which keeps the pointers in the stack valid.
class BoundedJson final : public nlohmann::json_sax<nlohmann::json> {
    using Json = nlohmann::json;
public:
    static std::optional<Json> parse(std::string_view input, std::size_t depth,
                                     std::size_t nodes = std::numeric_limits<std::size_t>::max()) {
        // The JSON lexer treats a raw NUL as end-of-input, even in a sized buffer.
        if (input.find('\0') != input.npos) {
            return std::nullopt;
        }
        BoundedJson reader(depth, nodes);
        if (!Json::sax_parse(input.begin(), input.end(), &reader)) {
            return std::nullopt;
        }
        return std::move(reader.root_);
    }

    bool null() override { return add(nullptr) != nullptr; }
    bool boolean(bool value) override { return add(value) != nullptr; }
    bool number_integer(number_integer_t value) override { return add(value) != nullptr; }
    bool number_unsigned(number_unsigned_t value) override { return add(value) != nullptr; }
    bool number_float(number_float_t value, const string_t&) override { return add(value) != nullptr; }
    bool string(string_t& value) override { return add(std::move(value)) != nullptr; }
    bool binary(binary_t&) override { return false; }
    bool start_object(std::size_t) override { return open(Json::object()); }
    bool start_array(std::size_t) override { return open(Json::array()); }
    bool end_object() override { stack_.pop_back(); return true; }
    bool end_array() override { stack_.pop_back(); return true; }
    bool key(string_t& value) override {
        if (stack_.back()->contains(value)) {
            return false;
        }
        key_ = std::move(value);
        return true;
    }
    bool parse_error(std::size_t, const std::string&, const nlohmann::detail::exception&) override {
        return false;
    }

private:
    BoundedJson(std::size_t depth, std::size_t nodes) : depth_(depth), remaining_(nodes) {}

    bool open(Json value) {
        if (stack_.size() == depth_) {
            return false;
        }
        auto* child = add(std::move(value));
        if (!child) {
            return false;
        }
        stack_.push_back(child);
        return true;
    }

    Json* add(Json value) {
        if (remaining_ == 0) {
            return nullptr;
        }
        --remaining_;
        if (stack_.empty()) {
            root_ = std::move(value);
            return &root_;
        }
        auto& parent = *stack_.back();
        if (parent.is_array()) {
            parent.push_back(std::move(value));
            return &parent.back();
        }
        return &parent.emplace(std::move(key_), std::move(value)).first.value();
    }

    std::size_t depth_;
    std::size_t remaining_;
    Json root_;
    std::vector<Json*> stack_;
    std::string key_;
};

} // namespace jgt::core::detail
