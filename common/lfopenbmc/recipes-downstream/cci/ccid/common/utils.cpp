#include "utils.hpp"

namespace ccid::utils
{

sdbusplus::message_t DBusHandler::getDbusPropertiesVariant(
    const char* serviceName, const char* objPath,
    const char* dbusInterface) const
{
    auto method = bus.new_method_call(serviceName, objPath,
                                      propertiesInterface, getAllMethod);
    method.append(dbusInterface);
    return bus.call(method);
}

GetSubTreeResponse DBusHandler::getSubtree(
    const std::string& path, int depth,
    const std::vector<std::string>& ifaceList) const
{
    auto method = bus.new_method_call(
        ObjectMapper::default_service, ObjectMapper::instance_path,
        ObjectMapper::interface, ObjectMapper::method_names::get_sub_tree);
    method.append(path, depth, ifaceList);
    auto reply = bus.call(method);
    GetSubTreeResponse response;
    reply.read(response);
    return response;
}

GetAssociatedSubTreeResponse DBusHandler::getAssociatedSubTree(
    const sdbusplus::object_path& objectPath,
    const sdbusplus::object_path& subtree, int depth,
    const std::vector<std::string>& ifaceList) const
{
    auto method = bus.new_method_call(
        ObjectMapper::default_service, ObjectMapper::instance_path,
        ObjectMapper::interface,
        ObjectMapper::method_names::get_associated_sub_tree);
    method.append(objectPath, subtree, depth, ifaceList);
    auto reply = bus.call(method);
    GetAssociatedSubTreeResponse response;
    reply.read(response);
    return response;
}

} // namespace ccid::utils