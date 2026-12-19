#include "DynamicHDT.h"

namespace DynamicHDT
{
    namespace
    {
        class Callback : public RE::BSScript::IStackCallbackFunctor
        {
        public:
            explicit Callback(std::function<void(const RE::BSScript::Variable&)> a_fn) :
                _fn(std::move(a_fn))
            {}

            void operator()(RE::BSScript::Variable a_result) override
            {
                if (_fn) {
                    _fn(a_result);
                }
            }

            void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

        private:
            std::function<void(const RE::BSScript::Variable&)> _fn;
        };

        bool Dispatch(std::string_view a_function, RE::BSScript::IFunctionArguments* a_args, std::function<void(const RE::BSScript::Variable&)> a_done)
        {
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            if (!vm) {
                logger::warn("Papyrus VM not ready, can't call DynamicHDT.{}", a_function);
                return false;
            }
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback(new Callback(std::move(a_done)));
            const bool ok = vm->DispatchStaticCall("DynamicHDT", RE::BSFixedString(a_function), a_args, callback);
            if (!ok) {
                logger::warn("DynamicHDT.{} could not be called (is FSMP installed and up to date?)", a_function);
            }
            return ok;
        }
    }

    bool QueryCurrentPhysicsFile(RE::Actor* a_actor, RE::TESObjectARMA* a_addon, StringResult a_done)
    {
        auto* args = RE::MakeFunctionArguments(std::move(a_actor), std::move(a_addon), false);
        return Dispatch("QueryCurrentPhysicsFile", args, [done = std::move(a_done)](const RE::BSScript::Variable& a_result) {
            std::string path;
            if (a_result.IsString()) {
                path = std::string(a_result.GetString());
            }
            done(std::move(path));
        });
    }

    bool ReloadPhysicsFile(RE::Actor* a_actor, RE::TESObjectARMA* a_addon, const std::string& a_newPath, BoolResult a_done)
    {
        auto* args = RE::MakeFunctionArguments(std::move(a_actor), std::move(a_addon), RE::BSFixedString(a_newPath), false, false);
        return Dispatch("ReloadPhysicsFile", args, [done = std::move(a_done)](const RE::BSScript::Variable& a_result) {
            done(a_result.IsBool() && a_result.GetBool());
        });
    }
}
