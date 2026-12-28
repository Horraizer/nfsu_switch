#pragma once
#include "nfsu/draw_commands.h"
#include "nfsu/race_session.h"
#include <memory>

namespace nfsu {
// Single-player, one-car scene from INGAMEB playlist list 9 (47BC7D).
// Deterministic port choice; retail can choose any of 2331..2334.
inline constexpr unsigned kFirstDriftStartScene=2333;
// Authored race start scene. Retail payloads are decoded at load, never embedded.
// Fractional skeletal poses use fenced streamed vertices; scene end retires the crowd after GO.
bool load_drift_start_pose(const std::filesystem::path&,const VehicleTrackCourse&,VehiclePose&,std::string&,const std::string& region="L1RB");
// Single-player road playlists in original47BC63. Variant is an index into
// retail data. Live races draw from the shared world generator.
unsigned road_start_playlist(unsigned racers,unsigned grid);
bool select_road_start_scene(FileSystemService&,const std::filesystem::path&,
                            unsigned racers,unsigned grid,unsigned variant,unsigned&,std::string&);
bool draw_road_start_scene(FileSystemService&,const std::filesystem::path&,
                          unsigned racers,unsigned grid,std::uint32_t& world_random,unsigned&,std::string&);
bool select_race_finish_scene(FileSystemService&,const std::filesystem::path&,
                              unsigned racers,unsigned place,unsigned track,
                              unsigned variant,unsigned&,std::string&,unsigned local_humans=1);
struct RoadStartCarTransform {
    std::array<float,3> position{},forward{};
};
struct RoadStartCarKeys;
// Original NIS wheel accumulator, in radians; retains each wheel's own phase.
float road_start_wheel_phase(float previous,float distance,float radius) noexcept;
// Half-speed native controller; true is the final, non-rolling placement.
bool advance_road_start_car(float& frame,float seconds,unsigned key_count) noexcept;
struct RaceStartClock {
    unsigned release=0,go=0,end=0,animated_slots=0;
    std::array<RoadStartCarTransform,4> release_cars{};
    std::shared_ptr<const RoadStartCarKeys> car_keys{};
};
std::unique_ptr<RaceStartCarMotion> make_road_start_motion(const VehicleTrackCourse&,
    std::shared_ptr<const RoadStartCarKeys>,std::string& error);
bool place_road_start_car(const VehicleTrackCourse&,const VehicleSpec&,const RoadStartCarTransform&,
                          VehicleVec3&,PlayerRigidMatrix&,std::string&);
// One immutable race load. A camera needs only scene boundaries and
// animation banks. Never retain file contents or handles between reads.
class StartSceneIndex {
public:
    struct Chunk {std::uint32_t id;std::uint64_t at,end;std::uint32_t mesh_hash=0;};
    void retain_cameras() noexcept;
    std::size_t size() const noexcept {return chunks_.size();}
    // The full directory is a loading temporary until retain_cameras().
    std::size_t retained_bytes() const noexcept {
        return cameras_only_?chunks_.capacity()*sizeof(Chunk):0;
    }
private:
    friend class StartCrowd;
    const std::vector<Chunk>& loadChunks(FileSystemService&,const std::filesystem::path&,
                                  std::vector<Chunk>& scratch,bool camera);
    std::filesystem::path path_;
    FileSystemService* files_=nullptr;
    std::uint64_t length_=0;
    std::vector<Chunk> chunks_;
    bool cameras_only_=false;
};
class StartCrowd {
public:
    // The optional index must outlive this object.
    explicit StartCrowd(StartSceneIndex* city=nullptr);
    ~StartCrowd();
    bool load(FileSystemService&, const std::filesystem::path&, std::string&, unsigned scene=2338, unsigned track=1003, const std::string& region="L1RA");
    // Persistent resource slots for unanimated WorldObjects in authored NIS
    // groups. Visibility follows the selected group, without rebasing poses.
    bool load_scene_models(FileSystemService&,const std::filesystem::path&,std::string&,
                           unsigned track,const std::string& region);
    bool scene_model_visible(std::size_t draw,unsigned scene) const;
    RaceStartClock clock() const;
    bool load_camera(FileSystemService&,const std::filesystem::path&,unsigned scene,
                     const std::string& region,RaceStartClock&,std::string&);
    bool load_finish_camera(FileSystemService&,const std::filesystem::path&,unsigned scene,
                            const std::string& region,const VehicleTrackCourse&,
                            std::string&);
    bool finish_camera(double seconds,OrbitCamera&,unsigned width,unsigned height) const;
    bool finish_car(unsigned slot,double seconds,const VehicleTrackCourse&,const VehicleSpec&,
                    VehicleState&,CarAnimationState&) const;
    const RecordedCommands& commands() const;
    void rebase(std::size_t);
    void frame(const RaceSession&);
    void released_wheels(const RaceSession&,CarAnimationState&) const;
    bool car(const RaceSession&,VehicleState&,CarAnimationState* animation=nullptr) const;
    bool camera(const RaceSession&, OrbitCamera&,unsigned width=1280,unsigned height=720) const;
    bool render(const RenderOptions&, Frame&, RenderStats&, std::string&) const;
    std::size_t draw_count() const;
    bool visible() const;
    std::size_t actor_count() const;
    std::uint64_t bytes() const;
private:
    bool load_models(FileSystemService&,const std::filesystem::path&,std::string&,
                     unsigned scene,unsigned track,const std::string& region,bool scene_models);
    bool load_camera_clip(FileSystemService&,const std::filesystem::path&,unsigned scene,
                          const std::string& region,RaceStartClock&,bool finish,std::string&);
    bool sample_camera(double frame,double clock,OrbitCamera&,unsigned width,unsigned height) const;
    StartSceneIndex* city_;
    struct Data;
    std::unique_ptr<Data> data_;
};
}
