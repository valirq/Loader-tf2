#pragma once

#include <cstddef>
#include <cstdlib>
#include <vector>
#include <main.h>

struct Particle
{
    ImVec2 position;
    ImVec2 velocity;
    float life;
    float size;
    ImU32 color;
};

std::vector<Particle> particles;
const int MAX_PARTICLES = 40;

void InitializeParticles()
{
    for (int i = 0; i < MAX_PARTICLES; ++i)
    {
        Particle particle{};

        particle.position = ImVec2(
            static_cast<float>(std::rand() % 700),
            static_cast<float>(std::rand() % 475));

        particle.velocity = ImVec2(
            0.0f,
            -(static_cast<float>(std::rand() % 20) / 100.0f + 0.2f));

        particle.life = 1.0f;
        particle.size = static_cast<float>(std::rand() % 3 + 1) * 0.5f;
        particle.color = IM_COL32(255, 255, 255, 96);

        particles.push_back(particle);
    }
}

void UpdateParticles(float deltaTime)
{
    for (std::size_t i = 0; i < particles.size(); ++i)
    {
        particles[i].position.y += particles[i].velocity.y * deltaTime * 60.0f;

        if (particles[i].position.y < 0.0f)
        {
            particles[i].position.y = 475.0f;
            particles[i].position.x = static_cast<float>(std::rand() % 700);
        }
    }
}

void RenderParticles()
{
    for (const Particle& particle : particles)
    {
        ImGui::GetWindowDrawList()->AddCircleFilled(
            particle.position,
            particle.size,
            particle.color);
    }
}