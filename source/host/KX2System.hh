#pragma once

#include "host/KDumpSystem.hh"

namespace Kinoko {

/// @brief X2 research mode (isolated branch obl-x2-import-feasibility; experiment only, no physics change).
/// @details Replays a ghost in-process, captures Contexts at a fresh-at-GO point and at chosen race rows, then tests whether a MINIMAL set of
/// heap regions imported from the row-R image into the GO-state memory reproduces the uninterrupted continuation (byte-exact over all KDMP
/// floats). Not a restoration engine.
/// Options: -g ghost.rkg -o <ignored> -r row,row,.. (race-row indices from the first race row) -k continuation rows -j out.json
class KX2System : public KDumpSystem {
public:
    bool run() override;
    void parseOptions(int argc, char **argv) override;

    static KX2System *CreateInstance();
    KX2System() = default;

private:
    const char *m_jsonName = nullptr;
    u32 m_k = 600;
    u32 m_rows[16] = {};
    u32 m_nrows = 0;
};

} // namespace Kinoko
