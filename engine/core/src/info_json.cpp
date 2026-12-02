#include "strata/core/info_json.h"

#include <cstdint>
#include <string_view>

#include "strata/core/build_info.h"
#include "strata/core/machine_info.h"

namespace strata::core {
namespace {

class JsonObjectWriter {
public:
    explicit JsonObjectWriter(std::string& out, int depth) : out_(out), depth_(depth) {
        out_ += "{";
    }

    void string_field(std::string_view key, std::string_view value) {
        begin_field(key);
        append_string(value);
    }

    void number_field(std::string_view key, std::uint64_t value) {
        begin_field(key);
        out_ += std::to_string(value);
    }

    void bool_field(std::string_view key, bool value) {
        begin_field(key);
        out_ += value ? "true" : "false";
    }

    void begin_object_field(std::string_view key) {
        begin_field(key);
    }

    void begin_array_field(std::string_view key) {
        begin_field(key);
        out_ += "[";
    }

    void array_element_separator() {
        out_ += array_first_ ? "\n" : ",\n";
        array_first_ = false;
        indent(depth_ + 2);
    }

    void end_array() {
        out_ += "\n";
        indent(depth_ + 1);
        out_ += "]";
        array_first_ = true;
    }

    void close() {
        out_ += "\n";
        indent(depth_);
        out_ += "}";
    }

    void append_string(std::string_view value) {
        out_ += '"';
        for (const char character : value) {
            append_escaped(character);
        }
        out_ += '"';
    }

private:
    void begin_field(std::string_view key) {
        out_ += first_ ? "\n" : ",\n";
        first_ = false;
        indent(depth_ + 1);
        append_string(key);
        out_ += ": ";
    }

    void indent(int levels) {
        out_.append(static_cast<std::size_t>(levels) * 2, ' ');
    }

    void append_escaped(char character) {
        switch (character) {
        case '"': out_ += "\\\""; break;
        case '\\': out_ += "\\\\"; break;
        case '\n': out_ += "\\n"; break;
        case '\r': out_ += "\\r"; break;
        case '\t': out_ += "\\t"; break;
        default:
            if (static_cast<unsigned char>(character) < 0x20) {
                out_ += ' ';
            } else {
                out_ += character;
            }
        }
    }

    std::string& out_;
    int depth_;
    bool first_ = true;
    bool array_first_ = true;
};

void write_machine(std::string& out, JsonObjectWriter& root, const MachineInfo& machine) {
    root.begin_object_field("machine");
    JsonObjectWriter writer(out, 1);
    writer.string_field("model", machine.model);
    writer.string_field("arch", machine.arch);
    writer.string_field("os_version", machine.os_version);
    writer.number_field("memory_bytes", machine.memory_bytes);
    writer.close();
}

void write_cores(std::string& out, JsonObjectWriter& root, const MachineInfo& machine) {
    root.begin_object_field("cores");
    JsonObjectWriter writer(out, 1);
    writer.number_field("hw.perflevel0.physicalcpu", machine.performance_cores);
    writer.number_field("hw.perflevel1.physicalcpu", machine.efficiency_cores);
    writer.number_field("logical", machine.logical_cpus);
    writer.close();
}

void write_compiler(std::string& out, JsonObjectWriter& root, const BuildInfo& build) {
    root.begin_object_field("compiler");
    JsonObjectWriter writer(out, 1);
    writer.string_field("id", build.compiler_id);
    writer.string_field("version", build.compiler_version);
    writer.string_field("banner", build.compiler_banner);
    writer.close();
}

void write_build(std::string& out, JsonObjectWriter& root, const BuildInfo& build) {
    root.begin_object_field("build");
    JsonObjectWriter writer(out, 1);
    writer.string_field("type", build.build_type);
    writer.string_field("compile_flags", build.compile_flags);
    writer.string_field("engine_module_flags", build.engine_module_flags);
    writer.string_field("sanitizer", build.sanitizer);
    writer.bool_field("ordered_merge", build.ordered_merge);
    writer.string_field("contact_order", build.contact_order);
    writer.close();
}

void write_dependencies(std::string& out, JsonObjectWriter& root) {
    root.begin_array_field("dependencies");
    for (const DependencyPin& pin : dependency_pins()) {
        root.array_element_separator();
        JsonObjectWriter writer(out, 2);
        writer.string_field("name", pin.name);
        writer.string_field("tag", pin.tag);
        writer.string_field("commit", pin.commit);
        writer.close();
    }
    root.end_array();
}

void write_git(std::string& out, JsonObjectWriter& root, const BuildInfo& build) {
    root.begin_object_field("git");
    JsonObjectWriter writer(out, 1);
    writer.string_field("commit", build.git_commit);
    writer.bool_field("dirty", build.git_dirty);
    writer.close();
}

}

std::string info_json() {
    const MachineInfo machine = read_machine_info();
    const BuildInfo build = build_info();
    std::string out;
    JsonObjectWriter root(out, 0);
    write_machine(out, root, machine);
    write_cores(out, root, machine);
    write_compiler(out, root, build);
    write_build(out, root, build);
    write_dependencies(out, root);
    write_git(out, root, build);
    root.close();
    out += "\n";
    return out;
}

}
