#include "uwupch.h"
#include "DX12Shader.h"
#include <d3d12shader.h>
namespace UwU_Engine
{
    bool DX12Shader::ReflectMaterial(MaterialLayout& layout) const
    {
        Microsoft::WRL::ComPtr<ID3D12ShaderReflection> reflection;
        if (FAILED(D3DReflect(ByteCode->GetBufferPointer(), ByteCode->GetBufferSize(), IID_PPV_ARGS(&reflection))))
            return false;
        D3D12_SHADER_DESC shader{};
        if (FAILED(reflection->GetDesc(&shader))) return false;
        for (UINT i = 0; i < shader.BoundResources; ++i)
        {
            D3D12_SHADER_INPUT_BIND_DESC binding{};
            if (FAILED(reflection->GetResourceBindingDesc(i, &binding))) return false;
            if (binding.Type == D3D_SIT_TEXTURE && binding.BindPoint == 0)
                layout.textureName = binding.Name;
            if (binding.Type != D3D_SIT_CBUFFER || binding.BindPoint != 1) continue;
            auto* buffer = reflection->GetConstantBufferByName(binding.Name);
            D3D12_SHADER_BUFFER_DESC desc{};
            if (FAILED(buffer->GetDesc(&desc)) || desc.Size > sizeof(MaterialConstants)) return false;
            for (UINT j = 0; j < desc.Variables; ++j)
            {
                auto* variable = buffer->GetVariableByIndex(j);
                D3D12_SHADER_VARIABLE_DESC v{};
                D3D12_SHADER_TYPE_DESC t{};
                if (FAILED(variable->GetDesc(&v)) || FAILED(variable->GetType()->GetDesc(&t))) return false;
                if (t.Type != D3D_SVT_FLOAT || t.Elements || t.Rows != 1 || t.Columns < 1 || t.Columns > 4
                    || v.StartOffset + t.Columns * sizeof(float) > sizeof(MaterialConstants))
                {
                    UWU_ENGINE_ERROR("Unsupported material parameter '{}'", v.Name);
                    return false;
                }
                MaterialField field{v.Name, v.StartOffset / 4, t.Columns};
                if (v.DefaultValue) std::memcpy(field.defaults.data(), v.DefaultValue, t.Columns * sizeof(float));
                layout.fields.push_back(std::move(field));
            }
        }
        return true;
    }

    bool DX12Shader::CompileFromFile(const std::wstring& filename,
        const std::string& entryPoint,
        const std::string& target)
    {
        UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(DEBUG) || defined(_DEBUG)
        flags |= D3DCOMPILE_DEBUG;
#endif

        Microsoft::WRL::ComPtr<ID3DBlob> errors;
        HRESULT hr = D3DCompileFromFile(filename.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
            entryPoint.c_str(), target.c_str(), flags, 0,
            &ByteCode, &errors);

        if (FAILED(hr))
        {
            if (errors)
                UWU_ENGINE_ERROR("Shader compilation failed: {}", (char*)errors->GetBufferPointer());
            return false;
        }
        return true;
    }

    bool DX12Shader::CompileFromString(const std::string& shaderCode,
        const std::string& entryPoint,
        const std::string& target)
    {
        UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(DEBUG) || defined(_DEBUG)
        flags |= D3DCOMPILE_DEBUG;
#endif

        Microsoft::WRL::ComPtr<ID3DBlob> errors;
        HRESULT hr = D3DCompile(shaderCode.c_str(), shaderCode.size(), nullptr,
            nullptr, nullptr, entryPoint.c_str(), target.c_str(),
            flags, 0, &ByteCode, &errors);

        if (FAILED(hr))
        {
            if (errors)
                UWU_ENGINE_ERROR("Shader compilation failed: {}", (char*)errors->GetBufferPointer());
            return false;
        }
        return true;
    }
}