#pragma once

namespace strata::jobs {

class JoinCounter;
class TaskContext;

struct Task {
    using Entry = void (*)(void* payload, TaskContext context);

    Entry entry = nullptr;
    void* payload = nullptr;
    JoinCounter* join = nullptr;
};

}
