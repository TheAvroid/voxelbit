// cowvec.h -- a vector that COPIES BY REFERENCE and duplicates only on a write.
//
// (2026-10-08, "faster, smoother reloads".) The terrain's two big fields -- the
// DEM's samples (forest.vbdem, 778 MB) and the cover's class/shore/deep grids
// (~400 MB) -- were plain std::vectors, so every copy of a VoxelTerrain copied
// 1.2 GB. The mesher keeps its own copy and takes a fresh one on every
// World::retargetTerrain: a cover swap measured 305-635 ms here (1015 ms in the
// player's game, 10-05), almost all of it this copy -- and the same freeze came
// with every terrain-code reload, every DEM edit and every step of the snow. The
// mesher's copy also held a second 1.2 GB of RAM for the whole session.
//
// Now a copy shares the buffer. Reading (anything const) never copies and costs
// one pointer more than a vector. WRITING through a copy that still shares --
// the main thread's terrain after the mesher took its copy, say -- first makes
// a private copy of its own, so the other side never sees a change it did not
// ask for. Nothing in the engine writes these after load except the live
// build's edits (a DEM diff, a cover swap -- which REPLACES the field and copies
// nothing), so in a session the 1.2 GB exists once.
//
// A non-const accessor checks the share count every call; the loops that write
// every cell run at load, where nothing shares yet.
#pragma once
#include <cstddef>
#include <memory>
#include <vector>

namespace v2 {

template <class T>
class CowVector {
  public:
    CowVector() : v_(std::make_shared<std::vector<T>>()) {}
    // A copy SHARES. No move operations are declared, so a move is this copy
    // too: the moved-from vector stays valid (and empty-or-shared), never null.
    CowVector(const CowVector &) = default;
    CowVector &operator=(const CowVector &) = default;

    size_t size() const { return v_->size(); }
    bool empty() const { return v_->empty(); }
    const T *data() const { return v_->data(); }
    const T &operator[](size_t i) const { return (*v_)[i]; }
    typename std::vector<T>::const_iterator begin() const { return v_->cbegin(); }
    typename std::vector<T>::const_iterator end() const { return v_->cend(); }

    // -- writes: a private copy first if anyone else still has this buffer --
    T *data() { return own().data(); }
    T &operator[](size_t i) { return own()[i]; }
    typename std::vector<T>::iterator begin() { return own().begin(); }
    typename std::vector<T>::iterator end() { return own().end(); }
    void resize(size_t n) { own().resize(n); }
    void resize(size_t n, const T &value) { own().resize(n, value); }
    void assign(size_t n, const T &value) { own().assign(n, value); }
    void clear() { own().clear(); }

    // How many fields hold this buffer (1 = this one alone)
    long sharers() const { return v_.use_count(); }

  private:
    std::vector<T> &own() {
        if (v_.use_count() > 1) v_ = std::make_shared<std::vector<T>>(*v_);
        return *v_;
    }
    std::shared_ptr<std::vector<T>> v_;
};

}  // namespace v2
