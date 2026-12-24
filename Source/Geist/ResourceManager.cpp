#include <Geist/ResourceManager.h>
#include <Geist/Config.h>
#include <Geist/Logging.h>
#include <Geist/Globals.h>
#include <raylib.h>
#include <raymath.h>

#include <fstream>
#include <sstream>

using namespace std;

namespace
{
	// Redist-relative. A shape mesh that is missing or fails to load draws this
	// instead of throwing out of model load and shutting the game down.
	const char* kMissingModelFallback = "Models/3dmodels/zzwrongcube.obj";

	bool ModelFileExists(const std::string& path)
	{
		return !path.empty() && FileExists(path.c_str());
	}
}

// Initialize static members
std::string ResourceManager::s_audioPath = "Audio/";

void ResourceManager::Init(const std::string& configfile)
{
	Config config;
	config.Load(configfile);

	// Load AudioPath from config if present
	std::string audioPath = config.GetString("AudioPath");
	if (!audioPath.empty())
	{
		s_audioPath = audioPath;
		Log("ResourceManager: AudioPath set to: " + s_audioPath);
	}
}

void ResourceManager::Shutdown()
{
	for (auto node = m_TextureList.begin(); node != m_TextureList.end(); ++node)
	{
		UnloadTexture(*(*node).second);
	}

	map<std::string, unique_ptr<Sound> >::iterator node2;
	for (auto node = m_SoundList.begin(); node != m_SoundList.end(); ++node)
	{
		UnloadSound(*(*node).second);
	}

	map<std::string, unique_ptr<Music> >::iterator node4;
	for (auto node = m_MusicList.begin(); node != m_MusicList.end(); ++node)
	{
		UnloadMusicStream(*(*node).second);
	}
}

void ResourceManager::Update()
{

}

bool ResourceManager::DoesFileExist(const std::string& fileName)
{
	map<std::string, unique_ptr<Texture> >::iterator node;
	node = m_TextureList.find(fileName);

	if (node == m_TextureList.end())
	{
		ifstream file(fileName.c_str());
		return file.good();
	}
	else
	{
		return true;
	}
}

bool ResourceManager::DoesTextureExist(const std::string& textureName)
{
	map<std::string, unique_ptr<Texture> >::iterator node;
	node = m_TextureList.find(textureName);

	return (node != m_TextureList.end());
}

void ResourceManager::AddTexture(const std::string& textureName, bool mipmaps)
{
	Log("Loading texture " + textureName);
	const std::string texturePath = m_TexturePathResolver ? m_TexturePathResolver(textureName) : textureName;
	m_TextureList[textureName] = std::make_unique<Texture>(LoadTexture(texturePath.c_str()));

	// Log texture info to verify it loaded correctly
	Texture* tex = m_TextureList[textureName].get();
	Log("Texture ID: " + std::to_string(tex->id) + ", Width: " + std::to_string(tex->width) + ", Height: " + std::to_string(tex->height));

	if (tex->id == 0 || tex->width == 0 || tex->height == 0)
	{
		Log("WARNING: Texture failed to load properly - file may not exist at path: " + textureName);
	}
	else
	{
		Log("Load successful.");
	}
}

void ResourceManager::AddTexture(Image& image, const std::string& textureName, bool mipmaps)
{
	Log("Loading texture " + textureName);
	m_TextureList[textureName] = std::make_unique<Texture>(LoadTextureFromImage(image));
	Log("Load successful.");
}

void ResourceManager::AddModel(const std::string& modelName)
{
	std::string path = modelName;
	if (!ModelFileExists(path))
	{
		Log("WARNING: Model not found: \"" + modelName + "\". Using " + std::string(kMissingModelFallback) + ".");
		if (modelName == kMissingModelFallback || !ModelFileExists(kMissingModelFallback))
		{
			throw std::string("Failed to load model " + modelName);
		}
		path = kMissingModelFallback;
	}

	Log("Loading model " + path);
	try
	{
		auto loaded = std::make_unique<RaylibModel>(path);
		// LoadModels decenters every mesh except flat.obj after a normal AddModel.
		// This copy is stored under the missing name, so decenter it here.
		if (path != modelName)
		{
			loaded->Decenter();
		}
		m_ModelList[modelName] = std::move(loaded);
	}
	catch (const std::string& error)
	{
		if (path == kMissingModelFallback)
		{
			throw;
		}

		Log("WARNING: " + error + ". Using " + std::string(kMissingModelFallback) + ".");
		if (modelName == kMissingModelFallback || !ModelFileExists(kMissingModelFallback))
		{
			throw;
		}

		auto loaded = std::make_unique<RaylibModel>(kMissingModelFallback);
		loaded->Decenter();
		m_ModelList[modelName] = std::move(loaded);
	}

	Log("Load successful.");
}

void ResourceManager::AddSound(const std::string& soundName)
{
	std::string fullPath = s_audioPath + soundName;
	Log("Loading sound " + fullPath);
	Sound sound = LoadSound(soundName.c_str());
	if (sound.frameCount == 0)
	{
		Wave wave = LoadWave(soundName.c_str());
		sound = LoadSoundFromWave(wave);
		UnloadWave(wave);
	}
	m_SoundList[soundName] = std::make_unique<Sound>(sound);
	Log("Load successful.");
}

void ResourceManager::AddMusic(const std::string& musicName)
{
	Log("Loading music " + musicName);
	m_MusicList[musicName] = std::make_unique<Music>(LoadMusicStream(musicName.c_str()));
	if (m_MusicList[musicName].get()->ctxData == nullptr)
	{
		m_MusicList.erase(musicName);
		Log("Load unsuccessful!");
	}
	else
	{
		Log("Load successful.");
	}
}

void ResourceManager::AddConfig(const std::string& configName)
{
	Log("Loading config " + configName);
	m_configList[configName] = std::make_unique<Config>();
	m_configList[configName]->Load(configName);
	Log("Load successful.");
}

Texture* ResourceManager::GetTexture(const std::string& Texturename, bool mipmaps)
{
	map<std::string, unique_ptr<Texture> >::iterator node;
	node = m_TextureList.find(Texturename);

	if (node != m_TextureList.end())
	{
		return (*node).second.get();
	}
	else
	{
		Log("Loading texture " + Texturename + " on the fly!");
		AddTexture(Texturename, mipmaps);
		return m_TextureList[Texturename].get();
	}
}

RaylibModel* ResourceManager::GetModel(const std::string& modelName)
{
	map<std::string, unique_ptr<RaylibModel> >::iterator node;
	node = m_ModelList.find(modelName);

	if (node != m_ModelList.end())
	{
		return (*node).second.get();
	}
	else
	{
		Log("Loading model " + modelName + " on the fly!");
		AddModel(modelName);
		return m_ModelList[modelName].get();
	}
}

Sound* ResourceManager::GetSound(const std::string& soundName)
{
	map<std::string, unique_ptr<Sound> >::iterator node;
	node = m_SoundList.find(soundName);

	if (node != m_SoundList.end())
	{
		return (*node).second.get();
	}
	else
	{
		AddSound(soundName);
		// if (IsSoundReady(*m_SoundList[soundName].get()))
		// {
			return m_SoundList[soundName].get();
		// }
		// else
		// {
		// 	m_SoundList.erase(soundName); // The sound didn't load correctly.
		// 	return nullptr;
		// }
	}
}

Music* ResourceManager::GetMusic(const std::string& musicName)
{
	map<std::string, unique_ptr<Music> >::iterator node;
	node = m_MusicList.find(musicName);

	if (node != m_MusicList.end())
	{
		return (*node).second.get();
	}

	AddMusic(musicName);
	if (m_MusicList.find(musicName) != m_MusicList.end())
	{
		return m_MusicList[musicName].get();
	}

	return nullptr;
}

Config* ResourceManager::GetConfig(const std::string& configName)
{
	map<std::string, unique_ptr<Config> >::iterator node;
	node = m_configList.find(configName);
	if (node != m_configList.end())
	{
		return (*node).second.get();
	}
	else
	{
		Log("Loading config " + configName + " on the fly!");
		AddConfig(configName);
		return m_configList[configName].get();
	}
}

//  Dumps the current texture list so it can be recreated (on res change or whatever)
void ResourceManager::ClearTextures()
{
	m_TextureList.clear();
}

//  Reloads a specific texture from disk (useful for hot-reloading during development)
void ResourceManager::ReloadTexture(const std::string& textureName)
{
	auto it = m_TextureList.find(textureName);
	if (it != m_TextureList.end())
	{
		Log("Reloading texture: " + textureName);

		// Unload the old texture from GPU
		UnloadTexture(*it->second);

		// Load the new texture from disk and store it IN-PLACE in the same Texture object
		// This preserves the pointer that existing Sprite objects are holding
		const std::string texturePath = m_TexturePathResolver ? m_TexturePathResolver(textureName) : textureName;
		*it->second = LoadTexture(texturePath.c_str());

		// Verify it loaded correctly
		Texture* tex = it->second.get();
		if (tex->id == 0 || tex->width == 0 || tex->height == 0)
		{
			Log("WARNING: Texture failed to reload - file may not exist at path: " + textureName);
		}
		else
		{
			Log("Reload successful. New size: " + std::to_string(tex->width) + "x" + std::to_string(tex->height));
		}
	}
	else
	{
		Log("WARNING: Cannot reload texture '" + textureName + "' - not currently loaded");
	}
}

//  Reloads all currently loaded textures from disk
void ResourceManager::ReloadAllTextures()
{
	Log("Reloading all textures (" + std::to_string(m_TextureList.size()) + " total)...");

	// Build list of texture names first (to avoid iterator invalidation)
	std::vector<std::string> textureNames;
	for (const auto& [name, texture] : m_TextureList)
	{
		textureNames.push_back(name);
	}

	// Reload each texture
	for (const std::string& name : textureNames)
	{
		ReloadTexture(name);
	}

	Log("All textures reloaded.");
}

void ResourceManager::AddModel(RaylibModel&& model, const std::string& meshName)
{
	m_ModelList[meshName] = std::make_unique<RaylibModel>(std::move(model));
}

void ResourceManager::UpdateModelTexture(const std::string& modelName, Texture2D texture)
{
	map<std::string, unique_ptr<RaylibModel> >::iterator node;
	node = m_ModelList.find(modelName);
	if (node != m_ModelList.end())
	{
		Log("Updating Textures for Model " + modelName);
		// Update the texture of the model here
		// Note: Raylib's Model struct doesn't support dynamic texture updates out of the box.
		int i = 0;
		while (i < m_ModelList[modelName]->GetModel().materialCount && m_ModelList[modelName]->GetModel().materials[i].maps[MATERIAL_MAP_DIFFUSE].texture.id != texture.id)
		{
			m_ModelList[modelName]->GetModel().materials[i].maps[MATERIAL_MAP_DIFFUSE].texture = texture;
			i++;
		}
	}
	else
	{
		Log("WARNING: Cannot update texture for model '" + modelName + "' - model not currently loaded");
	}
}