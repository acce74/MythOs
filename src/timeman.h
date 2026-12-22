/*
  Mythos chess engine, a UCI chess playing engine derived from Stockfish 19
  Copyright (C) 2026 Antonio Calzada.
*/

#ifndef TIMEMAN_H_INCLUDED
#define TIMEMAN_H_INCLUDED


#include <limits>

#include "misc.h"

namespace Stockfish {

class OptionsMap;
enum Color : u8;

namespace Search {
struct LimitsType;
}

// The TimeManagement class computes the optimal time to think depending on
// the maximum available time, the game move number, and other parameters.
class TimeManagement {
   public:
    void init(Search::LimitsType& limits,
              Color               us,
              int                 ply,
              const OptionsMap&   options,
              double&             originalTimeAdjust);

    TimePoint optimum() const;
    TimePoint maximum() const;
    template<typename FUNC>
    TimePoint elapsed(FUNC nodes) const {
        return useNodesTime ? TimePoint(nodes()) : elapsed_time();
    }
    TimePoint elapsed_time() const { return now() - startTime; }

    void clear();
    void advance_nodes_time(i64 nodes);

   private:
    static constexpr TimePoint NoBound = std::numeric_limits<TimePoint>::max() / 2;

    TimePoint startTime;
    TimePoint optimumTime = NoBound;
    TimePoint maximumTime = NoBound;

    // Related to 'nodes as time' mode:
    bool useNodesTime = false;
    i64  availableNodes = -1;
    int  previousMovesToGo = 0;
    i64  cyclicBudget = 0;
};

}  // namespace Stockfish

#endif  // #ifndef TIMEMAN_H_INCLUDED
