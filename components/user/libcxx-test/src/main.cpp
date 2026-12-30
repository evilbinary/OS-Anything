/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 */

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

struct Base {
    virtual int value() const { return 7; }
    virtual ~Base() = default;
};

struct Derived : Base {
    int value() const override { return 42; }
};

extern "C" int main() {
    std::printf("[libcxx-test] start\n");

    std::string text = "hello";
    text += " cxx";
    text.push_back('!');
    bool string_ok = text.size() == 10 && text == "hello cxx!";
    std::printf("[libcxx-test] string %s\n", string_ok ? "ok" : "fail");

    std::vector<int> values{5, 1, 4, 2, 3};
    std::sort(values.begin(), values.end());
    bool vector_ok = values.size() == 5 &&
                     values.front() == 1 && values.back() == 5 &&
                     values[2] == 3;
    std::printf("[libcxx-test] vector %s\n", vector_ok ? "ok" : "fail");

    std::map<int, std::string> labels;
    labels[2] = "two";
    labels[1] = "one";
    labels[3] = "three";
    bool map_ok = labels.size() == 3 && labels.begin()->first == 1 &&
                  labels[2] == "two" && labels.rbegin()->second == "three";
    std::printf("[libcxx-test] map %s\n", map_ok ? "ok" : "fail");

    std::unique_ptr<Base> object(new Derived());
    bool virtual_ok = object->value() == 42;
    std::printf("[libcxx-test] virtual %s\n", virtual_ok ? "ok" : "fail");

    auto pair = std::make_pair(6, 7);
    bool pair_ok = pair.first * pair.second == 42;
    std::printf("[libcxx-test] pair %s\n", pair_ok ? "ok" : "fail");

    bool all = string_ok && vector_ok && map_ok && virtual_ok && pair_ok;
    std::printf("[libcxx-test] %s\n", all ? "ok" : "fail");
    return all ? 0 : 1;
}
