#pragma once
#include "core.h"
#include <QLockFile>
#include <future>
namespace fw {
// Each window owns a distinct directory. A live lock prevents another window
// from treating its background checkpoint as a crashed session.
class Recovery {
    QString path, restored;
    std::unique_ptr<QLockFile> live, claim;
    std::future<QString> job;
    bool pending = false;
    QString finish();
    void resolve();

  public:
    static QString root();
    QString latest();
    bool owns(const QString& file) const;
    void changed() { pending = true; }
    QString checkpoint(const Project&);
    void clear();
    ~Recovery();
};
} // namespace fw
