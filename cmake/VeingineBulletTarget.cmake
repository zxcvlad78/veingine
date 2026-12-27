# CMake's FindBullet exposes library/include paths, not a native target.
# Recreate this link interface on the consumer machine; never export those paths.
if(NOT TARGET Bullet::VeingineDependencies)
    add_library(Bullet::VeingineDependencies INTERFACE IMPORTED)
    target_include_directories(Bullet::VeingineDependencies SYSTEM INTERFACE ${BULLET_INCLUDE_DIRS})
    target_link_libraries(Bullet::VeingineDependencies INTERFACE
        ${BULLET_DYNAMICS_LIBRARY} ${BULLET_COLLISION_LIBRARY} ${BULLET_MATH_LIBRARY})
endif()
