// fuelgx/fit_to_size.h
#pragma once

#include <iterator>
#include <vector>

namespace fuelgx
{

// Gives back the memory a vector holds beyond its elements. std::vector::shrink_to_fit() does nothing in the Vita's
// library when exceptions are off.
template <class T>
void FitToSize(std::vector<T>& v)
{
    if (v.capacity() > v.size())
        std::vector<T>(std::make_move_iterator(v.begin()), std::make_move_iterator(v.end())).swap(v);
}

} // namespace fuelgx
