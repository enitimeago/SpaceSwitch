// Sources of a local build: the .cpp files of <LHSYNC_LOCAL_DIR>/src define MakeLocalSources.
#pragma once
#include <memory>
#include <vector>

#include "service/head_sample_source.h"
#include "service/imu/imu_provider.h"
#include "service/stations/station_source.h"

namespace lhsync {

struct LocalSources {
  std::vector<std::unique_ptr<StationSource>> stations;
  std::vector<std::unique_ptr<ImuProvider>> imu;
  std::unique_ptr<HeadSampleSource> head;  // nullptr: none
};

LocalSources MakeLocalSources();

}  // namespace lhsync
